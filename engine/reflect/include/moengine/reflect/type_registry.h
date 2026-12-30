// Registration of components and the types they consist of.
//
//   registry.Enum<BodyType>("BodyType")
//       .Value("static", BodyType::kStatic)
//       .Value("dynamic", BodyType::kDynamic);
//   registry.Component<RigidBody>("RigidBody", /*version=*/1)
//       .Doc("Makes an entity move physically.")
//       .Field("type", &RigidBody::type)
//       .Field("mass", &RigidBody::mass).Range(0.001, 1e6).Unit("kg");
//
// Defaults are those of the C++ struct. Mistakes in registration are programmer
// errors and abort at startup.

#ifndef MOENGINE_REFLECT_TYPE_REGISTRY_H_
#define MOENGINE_REFLECT_TYPE_REGISTRY_H_

#include <concepts>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <vector>

#include "moengine/core/check.h"
#include "moengine/core/json.h"
#include "moengine/core/math.h"
#include "moengine/core/status.h"
#include "moengine/reflect/references.h"
#include "moengine/reflect/type_info.h"

namespace moengine {

class TypeRegistry;

namespace internal {

template <typename T>
inline constexpr bool kIsVector = false;
template <typename T>
inline constexpr bool kIsVector<std::vector<T>> = true;

template <typename T>
inline constexpr bool kIsOptional = false;
template <typename T>
inline constexpr bool kIsOptional<std::optional<T>> = true;

[[noreturn]] void FailUnregisteredType();

// Completes the last field of `info`, whose default is in `default_object`.
void FinishField(StructInfo& info, const void* default_object);
void SetDoc(StructInfo& info, std::string_view doc);
void SetRange(StructInfo& info, double min, double max);
void SetUnit(StructInfo& info, std::string_view unit);
void SetAssetType(StructInfo& info, std::string_view type);
void SetRequired(StructInfo& info);

}  // namespace internal

// Describes a struct. Doc, Range, Unit, Asset and Required apply to the field
// before them; Doc before any field applies to the struct.
template <typename T>
class StructBuilder {
 public:
  StructBuilder(TypeRegistry& registry, StructInfo& info)
      : registry_(registry), info_(info) {}

  template <typename Member>
  StructBuilder& Field(std::string_view name, Member T::* member);

  StructBuilder& Doc(std::string_view doc) {
    internal::SetDoc(info_, doc);
    return *this;
  }
  // Inclusive. Applies to each number of a vector or list.
  StructBuilder& Range(double min, double max) {
    internal::SetRange(info_, min, max);
    return *this;
  }
  StructBuilder& Unit(std::string_view unit) {
    internal::SetUnit(info_, unit);
    return *this;
  }
  StructBuilder& Asset(std::string_view type) {
    internal::SetAssetType(info_, type);
    return *this;
  }
  // See FieldInfo::required.
  StructBuilder& Required() {
    internal::SetRequired(info_);
    return *this;
  }
  // How to upgrade data from the next version that has no migration yet,
  // starting with version 1.
  StructBuilder& MigrateFromNext(Migration migration) {
    info_.migrations.push_back(std::move(migration));
    return *this;
  }

 private:
  TypeRegistry& registry_;
  StructInfo& info_;
};

template <typename E>
class EnumBuilder {
 public:
  explicit EnumBuilder(TypeInfo& type) : type_(type) {}

  EnumBuilder& Value(std::string_view name, E value) {
    const auto number = static_cast<int64_t>(value);
    for (const auto& [other_name, other_number] : type_.enum_values) {
      MO_CHECK(other_name != name && other_number != number,
               "enum value registered twice");
    }
    type_.enum_values.emplace_back(name, number);
    return *this;
  }

 private:
  TypeInfo& type_;
};

// Not thread-safe while registering. Descriptions live as long as the registry.
class TypeRegistry {
 public:
  TypeRegistry() = default;
  TypeRegistry(const TypeRegistry&) = delete;
  TypeRegistry& operator=(const TypeRegistry&) = delete;

  // Raise `version` when saved data changes its meaning, and add a migration.
  template <typename T>
  StructBuilder<T> Component(std::string_view name, int version = 1) {
    StructInfo& info = AddStruct<T>(name);
    MO_CHECK(version >= 1, "versions start at 1");
    info.version = version;
    components_.emplace(info.name, &info);
    return StructBuilder<T>(*this, info);
  }

  // A struct that components contain. Register it before them.
  template <typename T>
  StructBuilder<T> Struct(std::string_view name) {
    return StructBuilder<T>(*this, AddStruct<T>(name));
  }

  // Register enums and all their values before structs that use them.
  template <typename E>
    requires std::is_enum_v<E>
  EnumBuilder<E> Enum(std::string_view name) {
    TypeInfo& type = AddType(typeid(E), name);
    type.kind = TypeKind::kEnum;
    SetIntAccess<E>(type);
    return EnumBuilder<E>(type);
  }

  // kNotFound, with a suggestion, if there is no such component.
  StatusOr<const StructInfo*> FindComponent(std::string_view name) const;

  // Null if T is not registered as a component or struct.
  template <typename T>
  const StructInfo* Find() const {
    const auto it = types_.find(typeid(T));
    return it == types_.end() ? nullptr : it->second->structure;
  }

  // Sorted by name.
  const std::map<std::string, const StructInfo*, std::less<>>& components()
      const {
    return components_;
  }

  // Describes a field type, adding it if it is a built-in one or a list.
  template <typename T>
  const TypeInfo& Type();

 private:
  TypeInfo& AddType(std::type_index type, std::string_view name);
  StructInfo& AddStructInfo(std::type_index type, std::string_view name);

  template <typename T>
  static void Delete(void* object) {
    delete static_cast<T*>(object);
  }

  template <typename T>
  StructInfo& AddStruct(std::string_view name) {
    static_assert(std::is_class_v<T> && std::default_initializable<T> &&
                  std::copyable<T>);
    StructInfo& info = AddStructInfo(typeid(T), name);
    info.make = [] { return StructInfo::Object(new T(), &Delete<T>); };
    info.clone = [](const void* object) {
      return StructInfo::Object(new T(*static_cast<const T*>(object)),
                                &Delete<T>);
    };
    info.move_assign = [](void* to, void* from) {
      *static_cast<T*>(to) = std::move(*static_cast<T*>(from));
    };
    return info;
  }

  template <typename T>
  static void SetIntAccess(TypeInfo& type) {
    type.load_int = [](const void* value) {
      return static_cast<int64_t>(*static_cast<const T*>(value));
    };
    type.store_int = [](void* value, int64_t number) {
      *static_cast<T*>(value) = static_cast<T>(number);
    };
  }

  // Pointers keep addresses stable while the maps grow.
  std::map<std::type_index, std::unique_ptr<TypeInfo>> types_;
  std::vector<std::unique_ptr<StructInfo>> structs_;
  std::map<std::string, const StructInfo*, std::less<>> components_;
  std::vector<std::string> names_;
};

template <typename T>
const TypeInfo& TypeRegistry::Type() {
  if (const auto it = types_.find(typeid(T)); it != types_.end()) {
    return *it->second;
  }
  if constexpr (internal::kIsVector<T>) {
    using Element = T::value_type;
    static_assert(!std::same_as<Element, bool>,
                  "std::vector<bool> has no addressable elements");
    const TypeInfo& element = Type<Element>();
    TypeInfo& type = AddType(typeid(T), "");
    type.kind = TypeKind::kList;
    type.element = &element;
    type.list_size = [](const void* list) {
      return static_cast<const T*>(list)->size();
    };
    type.list_at = [](const void* list, size_t index) -> const void* {
      return &(*static_cast<const T*>(list))[index];
    };
    type.list_clear = [](void* list) { static_cast<T*>(list)->clear(); };
    type.list_append = [](void* list) -> void* {
      return &static_cast<T*>(list)->emplace_back();
    };
    return type;
  } else if constexpr (internal::kIsOptional<T>) {
    using Element = T::value_type;
    static_assert(!internal::kIsOptional<Element> &&
                      !std::same_as<Element, EntityId> &&
                      !std::same_as<Element, AssetRef>,
                  "null is already a value of this type");
    const TypeInfo& element = Type<Element>();
    TypeInfo& type = AddType(typeid(T), "");
    type.kind = TypeKind::kOptional;
    type.element = &element;
    type.optional_get = [](const void* optional) -> const void* {
      const T& value = *static_cast<const T*>(optional);
      return value ? &*value : nullptr;
    };
    type.optional_reset = [](void* optional) {
      static_cast<T*>(optional)->reset();
    };
    type.optional_emplace = [](void* optional) -> void* {
      return &static_cast<T*>(optional)->emplace();
    };
    return type;
  } else if constexpr (std::same_as<T, bool>) {
    TypeInfo& type = AddType(typeid(T), "");
    type.kind = TypeKind::kBool;
    return type;
  } else if constexpr (std::is_integral_v<T>) {
    static_assert(sizeof(T) <= 4, "other JSON tools cannot hold 64 bits");
    TypeInfo& type = AddType(typeid(T), "");
    type.kind = TypeKind::kInt;
    type.int_min = std::numeric_limits<T>::min();
    type.int_max = std::numeric_limits<T>::max();
    SetIntAccess<T>(type);
    return type;
  } else {
    constexpr auto kKind = [] {
      if constexpr (std::same_as<T, float>) return TypeKind::kFloat;
      if constexpr (std::same_as<T, std::string>) return TypeKind::kString;
      if constexpr (std::same_as<T, Vec2>) return TypeKind::kVec2;
      if constexpr (std::same_as<T, Vec3>) return TypeKind::kVec3;
      if constexpr (std::same_as<T, Vec4>) return TypeKind::kVec4;
      if constexpr (std::same_as<T, Quat>) return TypeKind::kQuat;
      if constexpr (std::same_as<T, Color>) return TypeKind::kColor;
      if constexpr (std::same_as<T, EntityId>) return TypeKind::kEntity;
      if constexpr (std::same_as<T, AssetRef>) return TypeKind::kAsset;
      if constexpr (std::same_as<T, Json>) return TypeKind::kJson;
      return TypeKind::kStruct;
    }();
    if constexpr (kKind == TypeKind::kStruct) {
      internal::FailUnregisteredType();
    } else {
      TypeInfo& type = AddType(typeid(T), "");
      type.kind = kKind;
      return type;
    }
  }
}

template <typename T>
template <typename Member>
StructBuilder<T>& StructBuilder<T>::Field(std::string_view name,
                                          Member T::* member) {
  FieldInfo& field = info_.fields.emplace_back();
  field.name = name;
  field.type = &registry_.template Type<Member>();
  field.address = [member](void* object) -> void* {
    return &(static_cast<T*>(object)->*member);
  };
  const T defaults;
  internal::FinishField(info_, &defaults);
  return *this;
}

}  // namespace moengine

#endif  // MOENGINE_REFLECT_TYPE_REGISTRY_H_
