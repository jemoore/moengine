#include "moengine/runtime/asset_store.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <span>
#include <utility>

#include "moengine/assets/cooked_file.h"
#include "moengine/core/json.h"
#include "moengine/reflect/fields.h"
#include "moengine/reflect/suggest.h"

namespace moengine {
namespace {

// Without the ending of the file. Nothing for an asset within a file.
std::string ShortPath(std::string_view path) {
  if (path.find('#') != std::string_view::npos) return "";
  const size_t name = path.rfind('/') + 1;  // 0 if there is none.
  const size_t dot = path.find('.', name);
  return dot == std::string_view::npos ? "" : std::string(path.substr(0, dot));
}

// Entities have an ID too, but also a name.
bool IsReference(const Json& json) {
  return json.is_object() && json.contains("id") &&
         json.size() == (json.contains("path") ? 2 : 1);
}

void CollectReferences(const Json& json, std::vector<AssetRef>& references) {
  if (IsReference(json)) {
    const StatusOr<AssetRef> asset = AssetRefFromJson(json);
    if (asset.ok()) references.push_back(*asset);
  }
  for (const Json& element : json) {
    if (element.is_structured()) CollectReferences(element, references);
  }
}

// Materials and prefabs are stored as JSON, and refer to other assets.
std::vector<AssetRef> ReferencesIn(std::string_view file) {
  std::vector<AssetRef> references;
  for (const AssetType type : {AssetType::kMaterial, AssetType::kPrefab}) {
    const StatusOr<std::string_view> text =
        DecodeCookedFile(file, type, /*version=*/1);
    if (!text.ok()) continue;
    const StatusOr<Json> json = ParseJson(*text);
    if (json.ok()) CollectReferences(*json, references);
  }
  return references;
}

}  // namespace

AssetStore::AssetStore(Logger& logger, JobSystem* jobs, Reader reader)
    : logger_(logger), jobs_(jobs), reader_(std::move(reader)) {}

// Fails only without memory, and jobs must not go on without this object.
// NOLINTNEXTLINE(bugprone-exception-escape)
AssetStore::~AssetStore() {
  SceneChanged();
  for (const JobSystem::Handle& job : forgotten_) jobs_->Wait(job);
}

void AssetStore::SetAssets(const std::vector<AssetRef>& assets) {
  by_path_.clear();
  by_short_path_.clear();
  paths_.clear();
  for (const AssetRef& asset : assets) {
    by_path_.emplace(asset.path, asset);
    paths_.emplace(asset.id, asset.path);
    std::string short_path = ShortPath(asset.path);
    if (!short_path.empty()) {
      by_short_path_.emplace(std::move(short_path), asset);
    }
  }
}

StatusOr<AssetRef> AssetStore::Find(std::string_view path) const {
  if (const auto it = by_path_.find(path); it != by_path_.end()) {
    return it->second;
  }
  const auto [begin, end] = by_short_path_.equal_range(path);
  if (begin == end) {
    std::vector<std::string_view> names;
    names.reserve(by_path_.size() + by_short_path_.size());
    for (const auto& [name, asset] : by_short_path_) names.push_back(name);
    for (const auto& [name, asset] : by_path_) names.push_back(name);
    return Status(StatusCode::kNotFound,
                  std::format("there is no asset \"{}\"{}", path,
                              DidYouMean(path, names)));
  }
  if (std::next(begin) != end) {
    return Status(
        StatusCode::kInvalidArgument,
        std::format("\"{}\" can be \"{}\" or \"{}\"", path, begin->second.path,
                    std::next(begin)->second.path));
  }
  return begin->second;
}

std::string AssetStore::PathOf(const AssetId& id) const {
  const auto it = paths_.find(id);
  return it == paths_.end() ? id.ToString() : it->second;
}

StatusOr<std::string> AssetStore::Load(const AssetId& id) const {
  std::shared_ptr<const std::string> file;
  {
    const std::scoped_lock lock(mutex_);
    const auto it = preloaded_.find(id);
    if (it != preloaded_.end()) file = it->second.file;
  }
  if (file) return *file;
  return reader_(id);
}

void AssetStore::LoadWithReferences(const AssetRef& asset) {
  std::vector<AssetRef> open = {asset};
  while (!open.empty()) {
    const AssetRef next = std::move(open.back());
    open.pop_back();
    if (next.id.is_nil()) continue;
    uint64_t ticket = 0;
    {
      const std::scoped_lock lock(mutex_);
      const auto [it, is_new] = preloaded_.try_emplace(next.id);
      it->second.scene = scene_;
      if (!is_new) continue;
      ticket = ++last_ticket_;
      it->second.ticket = ticket;
    }
    StatusOr<std::string> file = reader_(next.id);
    if (!file.ok()) {
      logger_.Warning("assets", file.status().message(),
                      {{"asset", next.path}});
      continue;
    }
    std::ranges::copy(ReferencesIn(*file), std::back_inserter(open));
    const std::scoped_lock lock(mutex_);
    // It is old if the file was dropped in the meantime.
    const auto it = preloaded_.find(next.id);
    if (it == preloaded_.end() || it->second.ticket != ticket) continue;
    it->second.file = std::make_shared<const std::string>(*std::move(file));
  }
}

void AssetStore::Preload(const std::vector<AssetRef>& assets,
                         std::function<void()> done) {
  Request request{.jobs = {}, .done = std::move(done)};
  for (const AssetRef& asset : assets) {
    if (jobs_) {
      request.jobs.push_back(
          jobs_->Submit([this, asset = asset] { LoadWithReferences(asset); }));
    } else {
      LoadWithReferences(asset);
    }
  }
  requests_.push_back(std::move(request));
}

bool AssetStore::IsDone(const Request& request) const {
  return std::ranges::all_of(
      request.jobs, [this](const auto& job) { return jobs_->IsDone(job); });
}

void AssetStore::Update(bool wait) {
  if (jobs_) {
    std::erase_if(forgotten_,
                  [this](const auto& job) { return jobs_->IsDone(job); });
  }
  // Without workers, jobs only run when something waits for them.
  wait |= jobs_ && jobs_->worker_count() == 0;
  size_t count = 0;
  for (; count < requests_.size(); ++count) {
    if (wait) {
      for (const auto& job : requests_[count].jobs) jobs_->Wait(job);
    }
    if (!IsDone(requests_[count])) break;
  }
  // `done` may call Preload.
  const auto end = requests_.begin() + static_cast<std::ptrdiff_t>(count);
  const std::vector<Request> finished(
      std::make_move_iterator(requests_.begin()), std::make_move_iterator(end));
  requests_.erase(requests_.begin(), end);
  for (const Request& request : finished) request.done();
}

void AssetStore::Drop(const AssetId& id) {
  const std::scoped_lock lock(mutex_);
  preloaded_.erase(id);
}

void AssetStore::SceneChanged() {
  for (Request& request : requests_) {
    std::ranges::move(request.jobs, std::back_inserter(forgotten_));
  }
  requests_.clear();
  const std::scoped_lock lock(mutex_);
  std::erase_if(preloaded_, [this](const auto& item) {
    return item.second.scene < scene_;
  });
  ++scene_;
}

}  // namespace moengine
