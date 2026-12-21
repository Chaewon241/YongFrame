#pragma once

// 맵 여러 개(docs/content-maps.md). 방 하나의 맵 목록과 출입구를 설정(PlayConfig)에서 만든다. 소켓과 시간을 모르는 순수
// 정의와 계산이다. 맵은 번호(map_id)로 구분하고 좌표는 맵마다 따로다(원점은 그 맵의 모서리). 농장 맵은 항상 0번이다.
//
// 출입구는 맵 가장자리의 한 구간이다. 몸 중심이 그 가장자리에서 exit_cross_distance_cm 이하(경계 포함)이고 가장자리
// 방향 좌표가 출입구 폭 안(경계 포함)이면 이웃 맵으로 넘어간다. 이웃 맵에서는 맞은편 출입구(이웃 맵에서 원래 맵으로
// 가는 출입구)에서 exit_arrival_distance_cm 안쪽에, 가장자리 방향 좌표를 그대로(출입구 폭 안으로 잘라) 도착한다.

#include <cstdint>
#include <vector>

#include "play/geometry.h"
#include "play/play_config.h"

namespace game::play {

inline constexpr std::uint32_t kFarmMapId = 0;

enum class MapKind : std::uint32_t {
  kFarm = 0,
  kForest = 1,
  kQuarry = 2,
};

// 출입구가 붙은 가장자리.
enum class MapEdge : std::uint32_t {
  kWest = 0,   // x = 0
  kEast = 1,   // x = 너비
  kSouth = 2,  // y = 0
  kNorth = 3,  // y = 높이
};

struct MapExit {
  MapEdge edge = MapEdge::kWest;
  std::uint32_t to_map_id = 0;
  float center = 0.0f;  // 가장자리 방향 좌표의 가운데(서/동 가장자리면 y, 남/북이면 x)
  float width = 0.0f;   // 가장자리 방향 폭

  double Low() const { return static_cast<double>(center) - static_cast<double>(width) * 0.5; }
  double High() const { return static_cast<double>(center) + static_cast<double>(width) * 0.5; }
};

// 맵 하나의 정의.
struct MapDef {
  std::uint32_t id = 0;
  MapKind kind = MapKind::kFarm;
  float width = 0.0f;
  float height = 0.0f;
  std::uint32_t tree_count = 0;
  std::uint32_t rock_count = 0;
  bool buildable = false;                // 집을 지을 수 있는 맵인가(농장만)
  float build_zone_half_size_cm = 0.0f;  // 건설 구역(맵 중앙 정사각형의 반). 0이면 맵 전체(kSingle에서만 0이 아니다)
  bool has_farmhouse = false;            // 시작 집(고정 물체)이 있는가(농장만)
  float node_center_clear_cm = 0.0f;     // 노드를 맵 중앙(시작 칸) 이 반지름 안에 두지 않는다. 0이면 제한 없음
  std::vector<MapExit> exits;
};

// 설정의 map_layout에 맞는 맵 목록. 번호 순서(맵 i의 id == i)이고 0번이 농장이다.
std::vector<MapDef> MakeMaps(const PlayConfig& config);
// kSingle 구성의 맵 하나(농장 맵에 노드, 구역, 시작 집이 모두 있고 출입구가 없다).
MapDef MakeSingleMap(const PlayConfig& config);

// 맵마다 다른 노드 배치 시드. 0번 맵은 layout_seed 그대로(kSingle의 배치가 이전과 같다).
std::uint64_t MapLayoutSeed(std::uint64_t layout_seed, std::uint32_t map_id);

// 몸 중심 (x, y)에서 그 가장자리까지의 거리.
double DistanceToEdge(const MapDef& map, MapEdge edge, double x, double y);
// 가장자리 방향 좌표(서/동이면 y, 남/북이면 x).
double AlongEdge(MapEdge edge, double x, double y);
// 출입구 가운데(가장자리 위의 점)의 좌표.
void ExitPoint(const MapDef& map, const MapExit& exit, float& x, float& y);
// 몸 중심 (x, y)가 넘어가는 출입구. 없으면 nullptr. 거리와 폭 모두 경계를 포함한다.
const MapExit* FindCrossingExit(const MapDef& map, double x, double y, double cross_distance);
// to_map_id로 가는 출입구. 없으면 nullptr.
const MapExit* FindExitTo(const MapDef& map, std::uint32_t to_map_id);
// 출입구 앞: 출입구 폭 x 가장자리에서 depth인 직사각형.
Rect ExitFront(const MapDef& map, const MapExit& exit, double depth);
// 출입구에서 inset만큼 안쪽, 가장자리 방향 좌표 along(출입구 폭 안으로 자른다)의 점.
void ArrivalPoint(const MapDef& map, const MapExit& exit, double along, double inset, float& x, float& y);

}  // namespace game::play
