#include "moengine/script/script_runner.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/core/math.h"
#include "moengine/reflect/suggest.h"
#include "moengine/scene/components.h"
#include "moengine/script/math_functions.h"
#include "moengine/script/script_component.h"
#include "moengine/script/script_json.h"
#include "moengine/script/script_property.h"
#include "script_classes.h"
#include "script_timers.h"

namespace moengine {

struct ScriptInstance : std::enable_shared_from_this<ScriptInstance> {
  Entity entity = kNullEntity;
  AssetRef script;
  std::optional<ScriptObject> self;  // None if the script cannot be used.
  bool started = false;
  bool start_worked = false;
  bool failed = false;  // Has stopped because of an error.
  bool ended = false;   // on_destroy was called, or is not needed.

  bool CanRun() const { return self && !failed && !ended; }
};

namespace {

using InstancePtr = std::shared_ptr<ScriptInstance>;

// A place in a Script component.
struct InstanceKey {
  Entity entity = kNullEntity;
  size_t index = 0;

  friend auto operator<=>(const InstanceKey&, const InstanceKey&) = default;
};

// Colliders that touch, seen from an entity with scripts.
struct TouchKey {
  Entity receiver = kNullEntity;
  Entity other = kNullEntity;  // The body.
  bool is_trigger = false;

  friend auto operator<=>(const TouchKey&, const TouchKey&) = default;
};

// "player" for "scripts/player.lua".
std::string_view NameOf(std::string_view path) {
  path = path.substr(path.find_last_of('/') + 1);
  return path.substr(0, path.find_last_of('.'));
}

void AddSubtree(const Scene& scene, Entity entity, std::vector<Entity>& list) {
  list.push_back(entity);
  // Grows while it is visited.
  for (size_t i = list.size() - 1; i < list.size(); ++i) {
    const std::span<const Entity> children = scene.Children(list[i]);
    list.insert(list.end(), children.begin(), children.end());
  }
}

}  // namespace

class ScriptRunner::Impl {
 public:
  explicit Impl(Options options)
      : logger_(*options.logger),
        load_script_(std::move(options.load_script)),
        vm_options_(std::move(options.vm)) {
    MO_CHECK(load_script_, "a function to load scripts is required");
    context_.find_asset = std::move(options.find_asset);
    context_.load_prefab = std::move(options.load_prefab);
    context_.set_properties = [this](Entity entity, const ScriptTable& values) {
      return SetProperties(entity, values);
    };
    RegisterMathFunctions(functions_);
    RegisterSceneFunctions(functions_, context_);
    RegisterOwnFunctions();
  }
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;
  ~Impl() = default;

  const FunctionRegistry& functions() const { return functions_; }
  FunctionRegistry& functions() {
    MO_CHECK(!vm_, "add functions before scripts run");
    return functions_;
  }

  ScriptVm& vm() {
    if (!vm_) {
      vm_options_.logger = &logger_;
      vm_options_.load_module = [this](std::string_view name) {
        return LoadModule(name);
      };
      vm_ = std::make_unique<ScriptVm>(functions_, vm_options_);
      classes_ = std::make_unique<ScriptClasses>(*vm_, context_, load_script_);
    }
    return *vm_;
  }

  void SetScene(Scene& scene) {
    vm();
    if (context_.scene) {
      Sync();
      for (const InstancePtr& instance : order_) End(*instance);
    }
    instances_.clear();
    order_.clear();
    touching_.clear();
    timers_.Clear();
    context_.scene = &scene;
    synced_version_.reset();
  }

  void FixedUpdate(float delta) {
    RunAll(ScriptCallback::kFixedUpdate, delta);
    EndQueued();
  }

  void DeliverContacts(std::span<const ContactEvent> events) {
    if (!context_.scene) return;
    // An entity can touch something in the step after it was created.
    StartNew();
    for (const ContactEvent& event : events) {
      const bool enter = event.kind == ContactEvent::Kind::kEnter;
      Touch(event.collider_a, event.body_a, event.body_b, event, enter,
            -event.normal);
      Touch(event.collider_b, event.body_b, event.body_a, event, enter,
            event.normal);
    }
    EndQueued();
  }

  void Update(float delta) {
    RunAll(ScriptCallback::kUpdate, delta);
    timers_.Advance(delta,
                    [this](const ScriptTimer& timer) { return Run(timer); });
    EndQueued();
  }

  std::function<void()> CallLater(const ScriptFunction& function) {
    ScriptTimer timer{.function = function};
    if (current_) timer.owner = current_;
    return [this, timer = std::move(timer)] { timers_.Add(timer, 0); };
  }

  Status Reload(const AssetRef& script) {
    return modules_.contains(script.id) ? ReloadAll() : ReloadOne(script);
  }

  Status ReloadOne(const AssetRef& script) {
    vm();
    MO_RETURN_IF_ERROR(classes_->Reload(script));
    // The map changes if a script creates something.
    std::vector<InstancePtr> instances;
    for (const auto& [key, instance] : instances_) {
      if (instance->script == script) instances.push_back(instance);
    }
    for (const InstancePtr& instance : instances) Renew(*instance);
    return OkStatus();
  }

  Status ReloadAll() {
    vm().ForgetModules();
    std::vector<AssetRef> scripts;
    scripts.reserve(classes_->all().size());
    for (const auto& [id, script] : classes_->all()) {
      scripts.push_back({.id = id, .path = script.path});
    }
    Status first;
    for (const AssetRef& script : scripts) {
      const Status status = ReloadOne(script);
      if (first.ok()) first = status;
    }
    return first;
  }

  StatusOr<Json> Evaluate(std::string_view code) {
    if (!context_.scene) {
      return Status(StatusCode::kFailedPrecondition, "there is no scene");
    }
    constexpr std::string_view kName = "console";
    StatusOr<ScriptFunction> function =
        vm().Load("return " + std::string(code), kName);
    if (!function.ok()) function = vm().Load(code, kName);
    MO_RETURN_IF_ERROR(function.status());
    MO_ASSIGN_OR_RETURN(const ScriptValue result,
                        classes_->Evaluate(*function));
    return DescribeScriptValue(result, *context_.scene);
  }

  std::vector<State> StatesOf(Entity entity) {
    std::vector<State> states;
    if (!context_.scene || !context_.scene->IsAlive(entity)) return states;
    const auto* const component = context_.scene->TryGet<Script>(entity);
    if (!component) return states;
    for (size_t i = 0; i < component->scripts.size(); ++i) {
      State state{.script = component->scripts[i].script,
                  .has_failed = false,
                  .fields = Json::object()};
      const auto it = instances_.find({.entity = entity, .index = i});
      // It does not exist before the first frame of the entity.
      if (it != instances_.end() && it->second->script == state.script) {
        const ScriptInstance& instance = *it->second;
        state.has_failed = instance.failed || !instance.self;
        if (instance.self) {
          // Fails if there is too little memory, for example.
          const StatusOr<ScriptValue> fields =
              classes_->Describe(*instance.self);
          state.fields = fields.ok()
                             ? DescribeScriptValue(*fields, *context_.scene)
                             : Json(fields.status().ToString());
        }
      }
      states.push_back(std::move(state));
    }
    return states;
  }

 private:
  // ---- Instances ----------------------------------------------------------

  // Makes the instances match the components.
  void Sync() {
    const Scene& scene = *context_.scene;
    if (synced_version_ == scene.version()) return;
    synced_version_ = scene.version();
    if (!NeedsSync()) return;
    synced_hierarchy_ = scene.hierarchy_version();
    has_unordered_ = false;

    // Loading a script runs its file, which can use other scripts. So
    // `instances_` must be right all the time, and can get more meanwhile.
    std::map<InstanceKey, InstancePtr> old = instances_;
    std::vector<InstancePtr> order;
    for (const Entity entity : scene.InOrder()) {
      const auto* const component = scene.TryGet<Script>(entity);
      if (!component) continue;
      // A copy, because a script that is loaded could change it.
      const std::vector<ScriptEntry> entries = component->scripts;
      for (size_t i = 0; i < entries.size(); ++i) {
        const InstanceKey key{.entity = entity, .index = i};
        const auto it = instances_.find(key);
        InstancePtr instance;
        if (it != instances_.end() && it->second->script == entries[i].script) {
          instance = it->second;
          old.erase(key);
        } else {
          instance = Create(entity, entries[i]);
          instances_.insert_or_assign(key, instance);
        }
        order.push_back(std::move(instance));
      }
    }
    order_ = std::move(order);
    // What is left was removed or replaced.
    for (const auto& [key, instance] : old) {
      const auto it = instances_.find(key);
      if (it != instances_.end() && it->second == instance) {
        instances_.erase(it);
      }
    }
    for (const auto& [key, instance] : old) End(*instance);
  }

  bool NeedsSync() const {
    const Scene& scene = *context_.scene;
    if (has_unordered_ || synced_hierarchy_ != scene.hierarchy_version()) {
      return true;
    }
    size_t count = 0;
    bool same = true;
    scene.ForEach<Script>([&](Entity entity, const Script& component) {
      count += component.scripts.size();
      for (size_t i = 0; same && i < component.scripts.size(); ++i) {
        const auto it = instances_.find({.entity = entity, .index = i});
        same = it != instances_.end() &&
               it->second->script == component.scripts[i].script;
      }
    });
    return !same || count != instances_.size();
  }

  InstancePtr Create(Entity entity, const ScriptEntry& entry) {
    auto instance = std::make_shared<ScriptInstance>();
    instance->entity = entity;
    instance->script = entry.script;
    if (entry.script.id.is_nil()) return instance;
    if (const Status status = CreateSelf(*instance, entry.properties);
        !status.ok()) {
      Report(*instance, status);
    }
    return instance;
  }

  // Leaves `self` empty if the script cannot be used.
  Status CreateSelf(ScriptInstance& instance, const Json& properties) {
    MO_ASSIGN_OR_RETURN(const ScriptClass* const script,
                        classes_->Get(instance.script));
    if (!script->usable) return OkStatus();
    const CurrentScope scope(*this, instance.shared_from_this());
    MO_ASSIGN_OR_RETURN(
        instance.self,
        classes_->Create(instance.script, instance.entity,
                         PropertiesOf(instance, *script, properties)));
    return OkStatus();
  }

  // The declared properties, with the values of the component. Wrong values are
  // reported and replaced by the default.
  ScriptTable PropertiesOf(const ScriptInstance& instance,
                           const ScriptClass& script, const Json& values) {
    ScriptTable result;
    for (const ScriptProperty& property : script.properties) {
      ScriptValue value = property.default_value;
      if (values.is_object() && values.contains(property.name)) {
        StatusOr<ScriptValue> given = classes_->property_types().FromJson(
            property, values[property.name], *context_.scene);
        if (given.ok()) {
          value = *std::move(given);
        } else {
          Report(instance,
                 given.status().WithContext("property " + property.name));
        }
      }
      result.Set(property.name, std::move(value));
    }
    return result;
  }

  // After its script was loaded again.
  void Renew(ScriptInstance& instance) {
    if (instance.ended || !context_.scene ||
        !context_.scene->IsAlive(instance.entity)) {
      return;
    }
    if (instance.failed && !instance.start_worked) instance.started = false;
    instance.failed = false;
    const Json properties = ComponentPropertiesOf(instance);
    Status status;
    if (instance.self) {
      const StatusOr<const ScriptClass*> script =
          classes_->Get(instance.script);
      status = script.ok() ? classes_->AddFields(
                                 *instance.self,
                                 PropertiesOf(instance, **script, properties))
                           : script.status();
    } else {
      status = CreateSelf(instance, properties);
    }
    if (!status.ok()) Report(instance, status);
  }

  Json ComponentPropertiesOf(const ScriptInstance& instance) const {
    const auto* const component =
        context_.scene->TryGet<Script>(instance.entity);
    if (component) {
      for (const ScriptEntry& entry : component->scripts) {
        if (entry.script == instance.script) return entry.properties;
      }
    }
    return Json::object();
  }

  // Creates what `entity` needs, without waiting for the next Sync.
  std::vector<InstancePtr> InstancesOf(Entity entity) {
    std::vector<InstancePtr> result;
    const auto* const component = context_.scene->TryGet<Script>(entity);
    if (!component) return result;
    const std::vector<ScriptEntry> entries = component->scripts;
    result.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
      const InstanceKey key{.entity = entity, .index = i};
      const auto it = instances_.find(key);
      if (it != instances_.end() && it->second->script == entries[i].script) {
        result.push_back(it->second);
        continue;
      }
      // Something else is here that must end. The next Sync does everything.
      if (it != instances_.end()) continue;
      InstancePtr instance = Create(entity, entries[i]);
      instances_.insert_or_assign(key, instance);
      has_unordered_ = true;
      synced_version_.reset();
      result.push_back(std::move(instance));
    }
    return result;
  }

  // ---- Calls --------------------------------------------------------------

  // What runs now, for the owner of timers.
  class CurrentScope {
   public:
    CurrentScope(Impl& impl, InstancePtr instance)
        : impl_(impl),
          previous_(std::exchange(impl.current_, std::move(instance))) {}
    ~CurrentScope() { impl_.current_ = previous_; }
    CurrentScope(const CurrentScope&) = delete;
    CurrentScope& operator=(const CurrentScope&) = delete;

   private:
    Impl& impl_;
    const InstancePtr previous_;
  };

  void Report(const ScriptInstance& instance, const Status& status) {
    std::string entity = "(destroyed)";
    if (context_.scene->IsAlive(instance.entity)) {
      entity = context_.scene->TryGet<Name>(instance.entity)->name;
    }
    logger_.Error("script", status.message(),
                  {{"entity", entity}, {"script", instance.script.path}});
  }

  void Call(ScriptInstance& instance, ScriptCallback callback,
            const ScriptValue& argument) {
    // A copy, because the instance may be replaced meanwhile.
    const std::optional<ScriptObject> self = instance.self;
    if (!self || !instance.CanRun()) return;
    const StatusOr<const ScriptClass*> script = classes_->Get(instance.script);
    if (!script.ok() || !(*script)->Has(callback)) return;
    const CurrentScope scope(*this, instance.shared_from_this());
    if (const Status status = classes_->Call(*self, callback, argument);
        !status.ok()) {
      instance.failed = true;
      Report(instance, status);
    }
  }

  void StartNew() {
    Sync();
    // Scripts can create more, which start the next time. Without that, one
    // that creates itself would never end.
    const std::vector<InstancePtr> order = order_;
    for (const InstancePtr& instance : order) {
      if (instance->started || !instance->CanRun()) continue;
      instance->started = true;
      Call(*instance, ScriptCallback::kStart, ScriptValue());
      instance->start_worked = !instance->failed;
    }
  }

  void RunAll(ScriptCallback callback, float delta) {
    if (!context_.scene) return;
    StartNew();
    const std::vector<InstancePtr> order = order_;
    for (const InstancePtr& instance : order) {
      if (!instance->started) continue;
      Call(*instance, callback, static_cast<double>(delta));
    }
  }

  // Has no effect the second time.
  void End(ScriptInstance& instance) {
    if (instance.started) {
      Call(instance, ScriptCallback::kDestroy, ScriptValue());
    }
    instance.ended = true;
  }

  // Ends the scripts of all entities that will be destroyed.
  void EndQueued() {
    if (!context_.scene) return;
    const Scene& scene = *context_.scene;
    // on_destroy can queue more.
    std::vector<Entity> entities;
    for (size_t i = 0; i < scene.queued_destroys().size(); ++i) {
      const Entity root = scene.queued_destroys()[i];
      if (!scene.IsAlive(root)) continue;
      entities.clear();
      AddSubtree(scene, root, entities);
      for (const Entity entity : entities) EndAllOf(entity);
    }
  }

  void EndAllOf(Entity entity) {
    std::vector<InstancePtr> instances;
    for (auto it = instances_.lower_bound({.entity = entity, .index = 0});
         it != instances_.end() && it->first.entity == entity; ++it) {
      instances.push_back(it->second);
    }
    for (const InstancePtr& instance : instances) End(*instance);
  }

  bool Run(const ScriptTimer& timer) {
    InstancePtr owner;
    if (timer.owner) {
      owner = timer.owner->lock();
      if (!owner || !owner->CanRun() ||
          !context_.scene->IsAlive(owner->entity)) {
        return false;
      }
    }
    const CurrentScope scope(*this, owner);
    const Status status = vm_->Call(timer.function).status();
    if (status.ok()) return true;
    if (owner) {
      Report(*owner, status.WithContext("timer"));
    } else {
      logger_.Error("script", status.WithContext("timer").message());
    }
    return false;
  }

  // ---- Contacts -----------------------------------------------------------

  void Touch(Entity collider, Entity body, Entity other,
             const ContactEvent& event, bool enter, const Vec3& normal) {
    TouchOne(collider, other, event, enter, normal);
    if (body != collider) TouchOne(body, other, event, enter, normal);
  }

  // Bodies can have several colliders. Scripts only hear of the first one that
  // touches and of the last one that no longer does.
  void TouchOne(Entity receiver, Entity other, const ContactEvent& event,
                bool enter, const Vec3& normal) {
    const TouchKey key{
        .receiver = receiver, .other = other, .is_trigger = event.is_trigger};
    if (enter) {
      if (++touching_[key] > 1) return;
    } else {
      const auto it = touching_.find(key);
      if (it == touching_.end() || --it->second > 0) return;
      touching_.erase(it);
    }
    if (!context_.scene->IsAlive(receiver)) return;

    if (event.is_trigger || !enter) {
      const ScriptCallback callback =
          event.is_trigger ? (enter ? ScriptCallback::kTriggerEnter
                                    : ScriptCallback::kTriggerExit)
                           : ScriptCallback::kCollisionExit;
      CallAllOf(receiver, callback, other);
      return;
    }
    ScriptTable contact;
    contact.Set("other", other);
    contact.Set("point", event.point);
    contact.Set("normal", normal);
    contact.Set("speed", static_cast<double>(event.speed));
    CallAllOf(receiver, ScriptCallback::kCollisionEnter, std::move(contact));
  }

  void CallAllOf(Entity entity, ScriptCallback callback,
                 const ScriptValue& argument) {
    for (const InstancePtr& instance : InstancesOf(entity)) {
      if (instance->started) Call(*instance, callback, argument);
    }
  }

  // ---- Functions for scripts ----------------------------------------------

  StatusOr<std::string> LoadModule(std::string_view name) {
    if (!context_.find_asset) {
      return Status(StatusCode::kNotFound, "there are no assets");
    }
    std::string path(name);
    std::ranges::replace(path, '.', '/');
    MO_ASSIGN_OR_RETURN(const AssetRef asset, context_.find_asset(path));
    modules_.insert(asset.id);
    MO_ASSIGN_OR_RETURN(Source source, load_script_(asset));
    return std::move(source.text);
  }

  // Gives each value to all scripts of the entity that declare it.
  Status SetProperties(Entity entity, const ScriptTable& values) {
    const std::vector<InstancePtr> instances = InstancesOf(entity);
    std::vector<ScriptTable> converted(instances.size());
    for (const auto& [name, value] : values.fields) {
      bool found = false;
      std::vector<std::string_view> names;
      for (size_t i = 0; i < instances.size(); ++i) {
        MO_ASSIGN_OR_RETURN(const ScriptClass* const script,
                            classes_->Get(instances[i]->script));
        for (const ScriptProperty& property : script->properties) {
          names.push_back(property.name);
          if (property.name != name) continue;
          found = true;
          StatusOr<ScriptValue> result =
              classes_->property_types().FromScript(property, value, context_);
          if (!result.ok()) return result.status().WithContext(name);
          converted[i].Set(name, *std::move(result));
        }
      }
      if (!found) {
        return Status(StatusCode::kNotFound,
                      std::format("no script of the entity has a property "
                                  "\"{}\"{}",
                                  name, DidYouMean(name, names)));
      }
    }
    for (size_t i = 0; i < instances.size(); ++i) {
      const std::optional<ScriptObject>& self = instances[i]->self;
      if (!self) continue;
      MO_RETURN_IF_ERROR(classes_->SetFields(*self, std::move(converted[i])));
    }
    return OkStatus();
  }

  StatusOr<std::optional<ScriptObject>> FindScript(Entity entity,
                                                   std::string_view name) {
    if (!context_.scene || !context_.scene->IsAlive(entity)) {
      return Status(StatusCode::kFailedPrecondition,
                    "the entity was destroyed");
    }
    for (const InstancePtr& instance : InstancesOf(entity)) {
      if (NameOf(instance->script.path) == name) return instance->self;
    }
    return std::nullopt;
  }

  StatusOr<int64_t> AddTimer(double seconds, const ScriptFunction& function,
                             bool repeat) {
    if (!(seconds >= 0) || !std::isfinite(seconds)) {
      return Status(StatusCode::kInvalidArgument,
                    "the time must not be negative");
    }
    ScriptTimer timer{.function = function};
    if (repeat) timer.interval = seconds;
    if (current_) timer.owner = current_;
    return timers_.Add(std::move(timer), seconds);
  }

  void RegisterOwnFunctions() {
    functions_.Add("Entity:script", {"self", "name"},
                   "The `self` of another script, such as \"player\" for "
                   "scripts/player.lua, or nil if the entity has none.",
                   [this](Entity entity, const std::string& name) {
                     return FindScript(entity, name);
                   });
    functions_.Add(
        "Timer.after", {"seconds", "callback"},
        "Calls a function once, after some time. Returns a number for "
        "Timer.cancel. The timer ends with the script that made it.",
        [this](double seconds, const ScriptFunction& callback) {
          return AddTimer(seconds, callback, /*repeat=*/false);
        });
    functions_.Add(
        "Timer.every", {"seconds", "callback"},
        "Calls a function again and again, at most once per frame. Otherwise "
        "like Timer.after.",
        [this](double seconds, const ScriptFunction& callback) {
          return AddTimer(seconds, callback, /*repeat=*/true);
        });
    functions_.Add("Timer.cancel", {"id"},
                   "Ends a timer, unless it has ended already.",
                   [this](int64_t id) { timers_.Cancel(id); });
  }

  Logger& logger_;
  const ScriptLoader load_script_;
  ScriptVm::Options vm_options_;
  ScriptContext context_;
  FunctionRegistry functions_;
  // Created last, so that references to functions end before it does.
  std::unique_ptr<ScriptVm> vm_;
  std::unique_ptr<ScriptClasses> classes_;

  std::map<InstanceKey, InstancePtr> instances_;
  std::vector<InstancePtr> order_;  // As they were at the last Sync.
  bool has_unordered_ = false;      // Whether some are not in `order_` yet.
  std::optional<uint64_t> synced_version_;
  uint64_t synced_hierarchy_ = 0;

  InstancePtr current_;
  std::set<AssetId> modules_;         // What `require` was used for.
  std::map<TouchKey, int> touching_;  // How many pairs of colliders.
  ScriptTimers timers_;
};

ScriptRunner::ScriptRunner(Options options)
    : impl_(std::make_unique<Impl>(std::move(options))) {}

ScriptRunner::~ScriptRunner() = default;

FunctionRegistry& ScriptRunner::functions() { return impl_->functions(); }
const FunctionRegistry& ScriptRunner::functions() const {
  return std::as_const(*impl_).functions();
}

void ScriptRunner::SetScene(Scene& scene) { impl_->SetScene(scene); }

std::function<void()> ScriptRunner::CallLater(const ScriptFunction& function) {
  return impl_->CallLater(function);
}

void ScriptRunner::FixedUpdate(float delta) { impl_->FixedUpdate(delta); }

void ScriptRunner::DeliverContacts(std::span<const ContactEvent> events) {
  impl_->DeliverContacts(events);
}

void ScriptRunner::Update(float delta) { impl_->Update(delta); }

Status ScriptRunner::Reload(const AssetRef& script) {
  return impl_->Reload(script);
}

Status ScriptRunner::ReloadAll() { return impl_->ReloadAll(); }

StatusOr<Json> ScriptRunner::Evaluate(std::string_view code) {
  return impl_->Evaluate(code);
}
std::vector<ScriptRunner::State> ScriptRunner::StatesOf(Entity entity) {
  return impl_->StatesOf(entity);
}
ScriptVm& ScriptRunner::vm() { return impl_->vm(); }

}  // namespace moengine
