#include "play/maps.h"

#include <algorithm>

namespace game::play {

MapDef MakeSingleMap(const PlayConfig& config) {
  MapDef map;
  map.id = kFarmMapId;
  map.kind = MapKind::kFarm;
  map.width = config.map_width_cm;
  map.height = config.map_height_cm;
  map.tree_count = config.tree_count;
  map.rock_count = config.rock_count;
  map.buildable = true;
  map.build_zone_half_size_cm = config.build_zone_half_size_cm;
  map.has_farmhouse = true;
  map.node_center_clear_cm = config.spawn_clear_radius_cm;
  return map;
}

std::vector<MapDef> MakeMaps(const PlayConfig& config) {
  if (config.map_layout == MapLayout::kSingle) {
    return {MakeSingleMap(config)};
  }
  // 농장(0) 가운데, 숲(1) 서쪽, 채석장(2) 동쪽. 출입구는 맞닿은 가장자리의 가운데.
  const float middle = config.map_height_cm * 0.5f;
  const float width = config.exit_width_cm;

  MapDef farm;
  farm.id = kFarmMapId;
  farm.kind = MapKind::kFarm;
  farm.width = config.map_width_cm;
  farm.height = config.map_height_cm;
  farm.buildable = true;
  farm.build_zone_half_size_cm = 0.0f;  // 맵 분리가 구역 분리를 대신한다: 농장 맵 전체가 건설 가능
  farm.has_farmhouse = true;
  farm.node_center_clear_cm = config.spawn_clear_radius_cm;  // 노드가 없으므로 쓰이지 않는다
  farm.exits = {MapExit{MapEdge::kWest, 1, middle, width}, MapExit{MapEdge::kEast, 2, middle, width}};

  MapDef forest;
  forest.id = 1;
  forest.kind = MapKind::kForest;
  forest.width = config.map_width_cm;
  forest.height = config.map_height_cm;
  forest.tree_count = config.tree_count;
  forest.exits = {MapExit{MapEdge::kEast, kFarmMapId, middle, width}};

  MapDef quarry;
  quarry.id = 2;
  quarry.kind = MapKind::kQuarry;
  quarry.width = config.map_width_cm;
  quarry.height = config.map_height_cm;
  quarry.rock_count = config.rock_count;
  quarry.exits = {MapExit{MapEdge::kWest, kFarmMapId, middle, width}};

  return {farm, forest, quarry};
}

std::uint64_t MapLayoutSeed(std::uint64_t layout_seed, std::uint32_t map_id) {
  if (map_id == 0) {
    return layout_seed;
  }
  // 맵 번호를 섞는다(splitmix64의 상태에 같은 상수를 더하면 수열이 몇 칸 밀릴 뿐이라 곱한 값을 xor한다).
  return layout_seed ^ (static_cast<std::uint64_t>(map_id) * 0xD1B54A32D192ED03ull);
}

double DistanceToEdge(const MapDef& map, MapEdge edge, double x, double y) {
  switch (edge) {
    case MapEdge::kWest: return x;
    case MapEdge::kEast: return static_cast<double>(map.width) - x;
    case MapEdge::kSouth: return y;
    case MapEdge::kNorth: return static_cast<double>(map.height) - y;
  }
  return 0.0;
}

double AlongEdge(MapEdge edge, double x, double y) {
  return edge == MapEdge::kWest || edge == MapEdge::kEast ? y : x;
}

void ExitPoint(const MapDef& map, const MapExit& exit, float& x, float& y) {
  switch (exit.edge) {
    case MapEdge::kWest: x = 0.0f; y = exit.center; return;
    case MapEdge::kEast: x = map.width; y = exit.center; return;
    case MapEdge::kSouth: x = exit.center; y = 0.0f; return;
    case MapEdge::kNorth: x = exit.center; y = map.height; return;
  }
}

const MapExit* FindCrossingExit(const MapDef& map, double x, double y, double cross_distance) {
  for (const MapExit& exit : map.exits) {
    const double along = AlongEdge(exit.edge, x, y);
    if (DistanceToEdge(map, exit.edge, x, y) <= cross_distance && along >= exit.Low() && along <= exit.High()) {
      return &exit;
    }
  }
  return nullptr;
}

const MapExit* FindExitTo(const MapDef& map, std::uint32_t to_map_id) {
  for (const MapExit& exit : map.exits) {
    if (exit.to_map_id == to_map_id) return &exit;
  }
  return nullptr;
}

Rect ExitFront(const MapDef& map, const MapExit& exit, double depth) {
  const double half_depth = depth * 0.5;
  const double half_width = static_cast<double>(exit.width) * 0.5;
  switch (exit.edge) {
    case MapEdge::kWest: return Rect{half_depth, exit.center, half_depth, half_width};
    case MapEdge::kEast: return Rect{static_cast<double>(map.width) - half_depth, exit.center, half_depth, half_width};
    case MapEdge::kSouth: return Rect{exit.center, half_depth, half_width, half_depth};
    case MapEdge::kNorth: return Rect{exit.center, static_cast<double>(map.height) - half_depth, half_width, half_depth};
  }
  return Rect{};
}

void ArrivalPoint(const MapDef& map, const MapExit& exit, double along, double inset, float& x, float& y) {
  const double clamped = std::clamp(along, exit.Low(), exit.High());
  switch (exit.edge) {
    case MapEdge::kWest: x = static_cast<float>(inset); y = static_cast<float>(clamped); return;
    case MapEdge::kEast: x = static_cast<float>(static_cast<double>(map.width) - inset); y = static_cast<float>(clamped); return;
    case MapEdge::kSouth: x = static_cast<float>(clamped); y = static_cast<float>(inset); return;
    case MapEdge::kNorth: x = static_cast<float>(clamped); y = static_cast<float>(static_cast<double>(map.height) - inset); return;
  }
}

}  // namespace game::play
