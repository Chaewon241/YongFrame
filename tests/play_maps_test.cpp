// 맵 여러 개의 순수 로직 시험(docs/content-maps.md 9절 완료 기준 1~4, 8, 9). 소켓도 시계도 없다. 시간은 방 틱(Room::Step)
// 으로만 흐른다. 기대값은 숫자를 직접 쓰지 않고 PlayConfig와 맵 정의(MakeMaps)에서 읽는다.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>

#include "play/maps.h"
#include "play/resources.h"
#include "play/room.h"

namespace game::play {
namespace {

constexpr float kDt = 0.05f;
constexpr std::uint32_t kForest = 1;
constexpr std::uint32_t kQuarry = 2;

const MapDef& Def(const Room& room, std::uint32_t map_id) { return room.map_def(map_id); }

// 맵에서 to_map으로 가는 출입구.
const MapExit& ExitTo(const Room& room, std::uint32_t map_id, std::uint32_t to_map) {
  const MapExit* exit = FindExitTo(Def(room, map_id), to_map);
  EXPECT_NE(exit, nullptr);
  return *exit;
}

// 사람의 몸(그 사람이 있는 맵에서).
const PlayerBody& BodyOf(const Room& room, std::uint64_t client_id) {
  const Member* member = room.FindByClient(client_id);
  EXPECT_NE(member, nullptr);
  const PlayerBody* body = room.world(member->map_id).Find(member->player_id);
  EXPECT_NE(body, nullptr);
  return *body;
}

std::uint32_t MapOf(const Room& room, std::uint64_t client_id) { return room.FindByClient(client_id)->map_id; }

// 점에서 선분까지의 거리.
double SegmentDistance(double px, double py, double x1, double y1, double x2, double y2) {
  const double dx = x2 - x1;
  const double dy = y2 - y1;
  const double length_sq = dx * dx + dy * dy;
  const double t = length_sq > 0.0 ? std::clamp(((px - x1) * dx + (py - y1) * dy) / length_sq, 0.0, 1.0) : 0.0;
  return std::hypot(x1 + t * dx - px, y1 + t * dy - py);
}

// 맵의 모든 노드가 출입구 앞과 도착 둘레를 피했는가(살아 있는 노드든 고갈된 노드든 자리는 같은 규칙).
void ExpectNodesClearOfExits(const PlayConfig& config, const Room& room, std::uint32_t map_id) {
  const MapDef& def = Def(room, map_id);
  for (const ResourceNode& node : room.resources(map_id).nodes()) {
    for (const MapExit& exit : def.exits) {
      EXPECT_FALSE(CircleOverlapsRect(node.x, node.y, config.node_collision_radius_cm,
                                      ExitFront(def, exit, config.exit_front_clear_cm)))
          << "맵 " << map_id << "의 노드 " << node.id << "가 출입구 앞에 있다 @(" << node.x << ", " << node.y << ")";
      float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
      ArrivalPoint(def, exit, exit.Low(), config.exit_arrival_distance_cm, x1, y1);
      ArrivalPoint(def, exit, exit.High(), config.exit_arrival_distance_cm, x2, y2);
      EXPECT_GE(SegmentDistance(node.x, node.y, x1, y1, x2, y2), static_cast<double>(config.arrival_clear_radius_cm))
          << "맵 " << map_id << "의 노드 " << node.id << "가 도착 자리 둘레에 있다";
    }
  }
}

// ============================================================ 1. 구성

TEST(MapLayoutTest, TheDefaultIsAFarmAForestAndAQuarryWithNodesOnlyOutsideTheFarm) {
  const PlayConfig config;
  ASSERT_EQ(config.map_layout, MapLayout::kFarmForestQuarry);
  Room room("000001", config);
  ASSERT_EQ(room.map_count(), 3u);
  EXPECT_EQ(Def(room, kFarmMapId).kind, MapKind::kFarm);
  EXPECT_EQ(Def(room, kForest).kind, MapKind::kForest);
  EXPECT_EQ(Def(room, kQuarry).kind, MapKind::kQuarry);
  for (std::uint32_t id = 0; id < room.map_count(); ++id) {
    EXPECT_EQ(Def(room, id).id, id);
    EXPECT_EQ(Def(room, id).width, config.map_width_cm);
    EXPECT_EQ(Def(room, id).height, config.map_height_cm);
  }

  EXPECT_TRUE(room.resources(kFarmMapId).nodes().empty()) << "농장에는 노드가 없다";
  const auto& trees = room.resources(kForest).nodes();
  const auto& rocks = room.resources(kQuarry).nodes();
  ASSERT_EQ(trees.size(), config.tree_count);
  ASSERT_EQ(rocks.size(), config.rock_count);
  // 노드 번호는 방 안에서 이어진다: 숲 1~30, 채석장 31~50.
  for (std::size_t i = 0; i < trees.size(); ++i) {
    EXPECT_EQ(trees[i].id, i + 1);
    EXPECT_EQ(trees[i].kind, ResourceKind::kTree);
  }
  for (std::size_t i = 0; i < rocks.size(); ++i) {
    EXPECT_EQ(rocks[i].id, config.tree_count + i + 1);
    EXPECT_EQ(rocks[i].kind, ResourceKind::kRock);
  }
  // 시작 집은 농장 맵에만.
  EXPECT_EQ(room.landmarks(kFarmMapId).size(), 1u);
  EXPECT_TRUE(room.landmarks(kForest).empty());
  EXPECT_TRUE(room.landmarks(kQuarry).empty());
  // 건설은 농장만, 농장은 구역 제한이 없다.
  EXPECT_TRUE(Def(room, kFarmMapId).buildable);
  EXPECT_EQ(Def(room, kFarmMapId).build_zone_half_size_cm, 0.0f);
  EXPECT_FALSE(Def(room, kForest).buildable);
  EXPECT_FALSE(Def(room, kQuarry).buildable);
}

TEST(MapLayoutTest, ExitsSitInTheMiddleOfTheSharedEdgesAndPointAtEachOther) {
  const PlayConfig config;
  Room room("000001", config);
  const MapDef& farm = Def(room, kFarmMapId);
  ASSERT_EQ(farm.exits.size(), 2u);
  const MapExit& west = ExitTo(room, kFarmMapId, kForest);
  const MapExit& east = ExitTo(room, kFarmMapId, kQuarry);
  EXPECT_EQ(west.edge, MapEdge::kWest);
  EXPECT_EQ(east.edge, MapEdge::kEast);
  EXPECT_EQ(ExitTo(room, kForest, kFarmMapId).edge, MapEdge::kEast);
  EXPECT_EQ(ExitTo(room, kQuarry, kFarmMapId).edge, MapEdge::kWest);
  EXPECT_EQ(Def(room, kForest).exits.size(), 1u);
  EXPECT_EQ(Def(room, kQuarry).exits.size(), 1u);
  for (const MapExit* exit : {&west, &east}) {
    EXPECT_EQ(exit->center, config.map_height_cm * 0.5f);
    EXPECT_EQ(exit->width, config.exit_width_cm);
    EXPECT_DOUBLE_EQ(exit->Low(), config.map_height_cm * 0.5 - config.exit_width_cm * 0.5);
    EXPECT_DOUBLE_EQ(exit->High(), config.map_height_cm * 0.5 + config.exit_width_cm * 0.5);
  }
}

TEST(MapLayoutTest, TheSameConfigGivesTheSameLayoutAndEachMapHasItsOwnSeed) {
  const PlayConfig config;
  Room a("000001", config);
  Room b("000002", config);
  for (std::uint32_t id = 0; id < a.map_count(); ++id) {
    const auto& na = a.resources(id).nodes();
    const auto& nb = b.resources(id).nodes();
    ASSERT_EQ(na.size(), nb.size());
    for (std::size_t i = 0; i < na.size(); ++i) {
      EXPECT_EQ(na[i].x, nb[i].x);
      EXPECT_EQ(na[i].y, nb[i].y);
    }
  }
  EXPECT_EQ(MapLayoutSeed(config.layout_seed, 0), config.layout_seed);
  EXPECT_NE(MapLayoutSeed(config.layout_seed, kForest), MapLayoutSeed(config.layout_seed, kQuarry));
  EXPECT_NE(MapLayoutSeed(config.layout_seed, kForest), config.layout_seed);
}

TEST(MapLayoutTest, TheSingleLayoutIsOneMapWithTheOldNodesZoneAndNoExits) {
  PlayConfig config;
  config.map_layout = MapLayout::kSingle;
  Room room("000001", config);
  ASSERT_EQ(room.map_count(), 1u);
  const MapDef& map = Def(room, kFarmMapId);
  EXPECT_TRUE(map.exits.empty());
  EXPECT_EQ(map.build_zone_half_size_cm, config.build_zone_half_size_cm);
  EXPECT_EQ(room.landmarks().size(), 1u);
  // 조각 2까지의 배치(ResourceField(config))와 노드 하나하나가 같다.
  const ResourceField old_layout(config);
  const auto& nodes = room.resources().nodes();
  ASSERT_EQ(nodes.size(), old_layout.nodes().size());
  ASSERT_EQ(nodes.size(), static_cast<std::size_t>(config.tree_count + config.rock_count));
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    EXPECT_EQ(nodes[i].id, old_layout.nodes()[i].id);
    EXPECT_EQ(nodes[i].x, old_layout.nodes()[i].x);
    EXPECT_EQ(nodes[i].y, old_layout.nodes()[i].y);
    EXPECT_EQ(nodes[i].kind, old_layout.nodes()[i].kind);
  }
}

TEST(MapLayoutTest, NodesAreNeverPlacedInFrontOfAnExitOrAroundAnArrivalSpot) {
  const PlayConfig config;
  Room room("000001", config);
  ExpectNodesClearOfExits(config, room, kForest);
  ExpectNodesClearOfExits(config, room, kQuarry);
}

TEST(MapLayoutTest, WithManyNodesTheExitsStillStayClear) {
  // 노드가 빽빽해도 출입구 앞과 도착 둘레만은 비어 있다(규칙이 우연히 지켜지는 것이 아님을 보인다).
  PlayConfig config;
  config.tree_count = 400;
  config.rock_count = 400;
  config.node_min_gap_cm = 100.0f;
  Room room("000001", config);
  EXPECT_GT(room.resources(kForest).nodes().size(), 200u);
  ExpectNodesClearOfExits(config, room, kForest);
  ExpectNodesClearOfExits(config, room, kQuarry);
}

TEST(MapLayoutTest, ExitFrontsAreTheDesignRectanglesOnBothSidesOfEveryExit) {
  // 출입구 앞 = 출입구 폭(가장자리 방향 2,300~2,700) x 가장자리에서 300 cm. 기대값은 ExitFront를 거치지 않고 설정에서 바로
  // 계산한다(노드 배치 시험은 ExitFront로 검사하므로, ExitFront가 틀리면 그 시험은 함께 틀려 잡지 못한다).
  const PlayConfig config;
  Room room("000001", config);
  const double depth = config.exit_front_clear_cm;
  const double low = config.map_height_cm * 0.5 - config.exit_width_cm * 0.5;
  const double high = config.map_height_cm * 0.5 + config.exit_width_cm * 0.5;
  const auto expect = [&](std::uint32_t map, std::uint32_t to, double x0, double x1) {
    const Rect front = ExitFront(Def(room, map), ExitTo(room, map, to), depth);
    EXPECT_DOUBLE_EQ(front.cx - front.hw, x0) << map << " -> " << to;
    EXPECT_DOUBLE_EQ(front.cx + front.hw, x1) << map << " -> " << to;
    EXPECT_DOUBLE_EQ(front.cy - front.hh, low) << map << " -> " << to;
    EXPECT_DOUBLE_EQ(front.cy + front.hh, high) << map << " -> " << to;
  };
  expect(kFarmMapId, kForest, 0.0, depth);
  expect(kFarmMapId, kQuarry, config.map_width_cm - depth, config.map_width_cm);
  expect(kForest, kFarmMapId, config.map_width_cm - depth, config.map_width_cm);
  expect(kQuarry, kFarmMapId, 0.0, depth);
}

TEST(MapLayoutTest, NodesKeepOutOfTheExitFrontsEvenWithoutTheArrivalClearance) {
  // 기본값에서는 도착 둘레(반지름 200 cm)가 출입구 앞을 거의 덮어 출입구 앞 규칙만 빠져도 드러나지 않는다. 도착 둘레를
  // 0으로 해 출입구 앞 규칙만 남기고 빽빽하게 놓는다.
  PlayConfig config;
  config.tree_count = 400;
  config.rock_count = 400;
  config.node_min_gap_cm = 100.0f;
  config.arrival_clear_radius_cm = 0.0f;
  Room room("000001", config);
  for (const std::uint32_t map : {kForest, kQuarry}) {
    const MapDef& def = Def(room, map);
    ASSERT_GT(room.resources(map).nodes().size(), 200u);
    for (const ResourceNode& node : room.resources(map).nodes()) {
      for (const MapExit& exit : def.exits) {
        EXPECT_FALSE(CircleOverlapsRect(node.x, node.y, config.node_collision_radius_cm,
                                        ExitFront(def, exit, config.exit_front_clear_cm)))
            << "맵 " << map << "의 노드 " << node.id << " @(" << node.x << ", " << node.y << ")";
      }
    }
  }
}

// ============================================================ 2. 방 틱 하나

TEST(RoomTickTest, EveryMapKeepsTheRoomTickWhereverPeopleAre) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  room.AddMember(2, "bob");
  ASSERT_TRUE(room.PlaceMember(2, kForest, 2500.0f, 2500.0f));
  for (int i = 0; i < 37; ++i) room.Step(kDt);
  EXPECT_EQ(room.tick(), 37u);
  for (std::uint32_t id = 0; id < room.map_count(); ++id) {
    EXPECT_EQ(room.world(id).tick(), room.tick()) << "맵 " << id << "(사람이 없는 채석장 포함)";
  }
}

TEST(RoomTickTest, TheGatherCooldownCountsRoomTicksAcrossAMapChange) {
  PlayConfig config;
  config.gather_range_cm = 100000.0f;
  Room room("000001", config);
  room.AddMember(1, "alice");
  ASSERT_TRUE(room.PlaceMember(1, kForest, 2500.0f, 2500.0f));
  ASSERT_EQ(room.Gather(1, 1).status, GatherStatus::kOk);
  // 농장으로 넘어갔다가 바로 돌아온다(맵 이동 자체는 틱을 쓰지 않는다).
  room.Step(kDt);
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 2500.0f, 2500.0f));
  room.Step(kDt);
  ASSERT_TRUE(room.PlaceMember(1, kForest, 2500.0f, 2500.0f));
  while (room.tick() < config.gather_cooldown_ticks - 1) room.Step(kDt);
  EXPECT_EQ(room.Gather(1, 1).status, GatherStatus::kCooldown) << "쿨다운 - 1틱";
  room.Step(kDt);
  EXPECT_EQ(room.Gather(1, 1).status, GatherStatus::kOk) << "쿨다운 틱에 정확히 허용";
}

TEST(RoomTickTest, TheClockRunsTheSameWhicheverMapPeopleAreIn) {
  PlayConfig config;
  config.bench_day_ticks = 100;
  Room room("000001", config);
  room.AddMember(1, "alice");
  ASSERT_TRUE(room.PlaceMember(1, kQuarry, 2500.0f, 2500.0f));
  for (int i = 0; i < 99; ++i) room.Step(kDt);
  EXPECT_EQ(room.DayElapsed(), 99u);
  EXPECT_EQ(room.ShouldEndDay(room.tick()), NightTrigger::kNone);
  room.Step(kDt);
  EXPECT_EQ(room.ShouldEndDay(room.tick()), NightTrigger::kForced);
}

// ============================================================ 3. 넘어가는 판정

class CrossingTest : public ::testing::Test {
 protected:
  CrossingTest() : room_("000001", config_) { room_.AddMember(1, "alice"); }

  // 사람을 농장의 (x, y)에 세우고(멈춘 채) 한 틱 돌린 뒤 어느 맵에 있는지.
  std::uint32_t MapAfterStandingAt(float x, float y) {
    EXPECT_TRUE(room_.PlaceMember(1, kFarmMapId, x, y));
    room_.TakeMapChanges();
    room_.Step(kDt);
    return MapOf(room_, 1);
  }

  const PlayConfig config_;
  Room room_;
};

TEST_F(CrossingTest, TheCrossDistanceIsInclusiveOnTheWestExit) {
  const float middle = config_.map_height_cm * 0.5f;
  EXPECT_EQ(MapAfterStandingAt(config_.exit_cross_distance_cm + 0.1f, middle), kFarmMapId) << "50.1 cm는 넘어가지 않는다";
  EXPECT_EQ(MapAfterStandingAt(config_.exit_cross_distance_cm, middle), kForest) << "정확히 50.0 cm는 넘어간다";
}

TEST_F(CrossingTest, TheCrossDistanceIsInclusiveOnTheEastExit) {
  const float middle = config_.map_height_cm * 0.5f;
  const float edge = config_.map_width_cm;
  EXPECT_EQ(MapAfterStandingAt(edge - config_.exit_cross_distance_cm - 0.1f, middle), kFarmMapId);
  EXPECT_EQ(MapAfterStandingAt(edge - config_.exit_cross_distance_cm, middle), kQuarry);
}

TEST_F(CrossingTest, BothEndsOfTheExitWidthAreInsideAndJustBeyondIsNot) {
  const MapExit& west = ExitTo(room_, kFarmMapId, kForest);
  const float x = config_.player_radius_cm;  // 가장자리에 붙은 몸
  const float low = static_cast<float>(west.Low());
  const float high = static_cast<float>(west.High());
  EXPECT_EQ(MapAfterStandingAt(x, low - 0.1f), kFarmMapId) << "2,299.9";
  EXPECT_EQ(MapAfterStandingAt(x, high + 0.1f), kFarmMapId) << "2,700.1";
  EXPECT_EQ(MapAfterStandingAt(x, low), kForest) << "2,300.0";
  ASSERT_TRUE(room_.PlaceMember(1, kFarmMapId, 2500.0f, 2500.0f));
  EXPECT_EQ(MapAfterStandingAt(x, high), kForest) << "2,700.0";
}

TEST_F(CrossingTest, WalkingIntoTheWestExitCrossesAndWalkingIntoAPlainEdgeIsBlocked) {
  // 출입구가 아닌 가장자리: 계속 걸어도 맵 경계(몸 반지름)에서 멈춘다.
  ASSERT_TRUE(room_.PlaceMember(1, kFarmMapId, 300.0f, 1000.0f));
  ASSERT_EQ(room_.ApplyInput(1, 1, -1.0f, 0.0f), InputResult::kApplied);
  for (int i = 0; i < 40; ++i) room_.Step(kDt);
  EXPECT_EQ(MapOf(room_, 1), kFarmMapId);
  EXPECT_FLOAT_EQ(BodyOf(room_, 1).x, config_.player_radius_cm);

  // 출입구로 걸어가면 넘어간다.
  ASSERT_TRUE(room_.PlaceMember(1, kFarmMapId, 300.0f, config_.map_height_cm * 0.5f));
  room_.TakeMapChanges();
  for (int i = 0; i < 40 && MapOf(room_, 1) == kFarmMapId; ++i) room_.Step(kDt);
  EXPECT_EQ(MapOf(room_, 1), kForest);
  const auto changes = room_.TakeMapChanges();
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].player_id, room_.FindByClient(1)->player_id);
  EXPECT_EQ(changes[0].from_map_id, kFarmMapId);
  EXPECT_EQ(changes[0].to_map_id, kForest);
  EXPECT_TRUE(changes[0].through_exit);
  EXPECT_EQ(room_.world(kFarmMapId).Find(room_.FindByClient(1)->player_id), nullptr) << "옛 맵의 월드에서 빠진다";
}

TEST_F(CrossingTest, ASleepingPlayerDoesNotCross) {
  // 시작 집 앞에서 잠든 뒤 출입구 위로 옮겨 놓는다(관리용 PlaceMember). 잠든 사람은 넘어가지 않는다.
  ASSERT_TRUE(room_.PlaceMember(1, kFarmMapId, config_.farmhouse_x_cm,
                                config_.farmhouse_y_cm - config_.farmhouse_height_cm * 0.5f - 50.0f));
  ASSERT_EQ(room_.Sleep(1, true).status, SleepStatus::kOk);
  EXPECT_EQ(MapAfterStandingAt(config_.player_radius_cm, config_.map_height_cm * 0.5f), kFarmMapId);
  EXPECT_TRUE(room_.TakeMapChanges().empty());
  // 깨면 다음 틱에 넘어간다.
  ASSERT_EQ(room_.Sleep(1, false).status, SleepStatus::kOk);
  room_.Step(kDt);
  EXPECT_EQ(MapOf(room_, 1), kForest);
}

TEST_F(CrossingTest, APlayerCrossesAtMostOncePerTick) {
  EXPECT_EQ(MapAfterStandingAt(config_.player_radius_cm, config_.map_height_cm * 0.5f), kForest);
  EXPECT_EQ(room_.TakeMapChanges().size(), 1u);
  // 도착 자리는 숲의 넘어가는 구역 밖이라, 멈춰 있으면 다음 틱에도 숲에 있다.
  room_.Step(kDt);
  EXPECT_EQ(MapOf(room_, 1), kForest);
  EXPECT_TRUE(room_.TakeMapChanges().empty());
}

TEST_F(CrossingTest, SeveralPlayersCrossInTheSameTickInPlayerOrder) {
  room_.AddMember(2, "bob");
  room_.AddMember(3, "carol");
  const float middle = config_.map_height_cm * 0.5f;
  ASSERT_TRUE(room_.PlaceMember(3, kFarmMapId, config_.player_radius_cm, middle));
  ASSERT_TRUE(room_.PlaceMember(1, kFarmMapId, config_.map_width_cm - config_.player_radius_cm, middle));
  ASSERT_TRUE(room_.PlaceMember(2, kFarmMapId, config_.player_radius_cm, middle + 100.0f));
  room_.TakeMapChanges();
  room_.Step(kDt);
  const auto changes = room_.TakeMapChanges();
  ASSERT_EQ(changes.size(), 3u);
  EXPECT_EQ(changes[0].player_id, 1u);
  EXPECT_EQ(changes[0].to_map_id, kQuarry);
  EXPECT_EQ(changes[1].player_id, 2u);
  EXPECT_EQ(changes[1].to_map_id, kForest);
  EXPECT_EQ(changes[2].player_id, 3u);
  EXPECT_EQ(changes[2].to_map_id, kForest);
  // 같은 맵에 함께 도착한 두 사람은 겹쳐도 된다(사람끼리는 충돌하지 않는다).
  EXPECT_EQ(room_.world(kForest).players().size(), 2u);
}

// ============================================================ 4. 도착

TEST_F(CrossingTest, ArrivalIsInsideTheOppositeExitKeepingTheAlongCoordinateDirectionAndSequence) {
  const MapExit& west = ExitTo(room_, kFarmMapId, kForest);
  const float y = static_cast<float>(west.Low()) + 37.0f;
  ASSERT_TRUE(room_.PlaceMember(1, kFarmMapId, config_.exit_cross_distance_cm + 5.0f, y));
  ASSERT_EQ(room_.ApplyInput(1, 7, -1.0f, 0.0f), InputResult::kApplied);
  room_.Step(kDt);  // 걸어서 넘어가는 거리 안으로 들어간다
  ASSERT_EQ(MapOf(room_, 1), kForest);
  const PlayerBody& body = BodyOf(room_, 1);
  EXPECT_FLOAT_EQ(body.x, config_.map_width_cm - config_.exit_arrival_distance_cm) << "숲 동쪽 출입구에서 150 cm 안쪽";
  EXPECT_FLOAT_EQ(body.y, y) << "가장자리 방향 좌표 유지";
  EXPECT_FLOAT_EQ(body.dir_x, -1.0f) << "이동 방향 유지";
  EXPECT_FLOAT_EQ(body.dir_y, 0.0f);
  EXPECT_EQ(body.last_input_seq, 7u) << "입력 번호 유지";
  EXPECT_EQ(room_.ApplyInput(1, 7, 1.0f, 0.0f), InputResult::kStale) << "같은 번호는 여전히 오래된 입력";

  // 같은 방향을 계속 누르면 숲 안으로 걸어 들어간다(되돌아가지 않는다).
  const float arrived_x = body.x;
  for (int i = 0; i < 20; ++i) room_.Step(kDt);
  EXPECT_EQ(MapOf(room_, 1), kForest);
  EXPECT_LT(BodyOf(room_, 1).x, arrived_x);
}

TEST_F(CrossingTest, ComingBackArrivesInsideTheFarmsWestExit) {
  ASSERT_TRUE(room_.PlaceMember(1, kForest, config_.map_width_cm - config_.player_radius_cm, 2400.0f));
  room_.TakeMapChanges();
  room_.Step(kDt);
  ASSERT_EQ(MapOf(room_, 1), kFarmMapId);
  EXPECT_FLOAT_EQ(BodyOf(room_, 1).x, config_.exit_arrival_distance_cm);
  EXPECT_FLOAT_EQ(BodyOf(room_, 1).y, 2400.0f);
  const auto changes = room_.TakeMapChanges();
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].from_map_id, kForest);
  EXPECT_EQ(changes[0].to_map_id, kFarmMapId);
}

TEST(ArrivalSpotTest, ABlockedArrivalSpotUsesTheNearestFreeSpot) {
  // 도착 자리에 구조물이 있으면 가장 가까운 빈 자리(AddPlayer와 같은 규칙)에 둔다.
  const PlayConfig config;
  World world(config);
  ResourceField nodes(config, NodeLayout{});
  StructureSet structures(config);
  structures.Add(StructureType::kHouse, 4850.0f, 2500.0f);
  world.AttachObstacles(&nodes, &structures);
  PlayerBody body;
  body.id = 9;
  body.x = 4850.0f;
  body.y = 2500.0f;
  body.dir_x = -1.0f;
  body.last_input_seq = 3;
  ASSERT_TRUE(world.InsertPlayer(body));
  const PlayerBody* placed = world.Find(9);
  ASSERT_NE(placed, nullptr);
  EXPECT_TRUE(world.IsFree(placed->x, placed->y));
  EXPECT_FALSE(placed->x == 4850.0f && placed->y == 2500.0f);
  EXPECT_LE(std::hypot(placed->x - 4850.0, placed->y - 2500.0), 400.0) << "가까운 자리";
  EXPECT_FLOAT_EQ(placed->dir_x, -1.0f);
  EXPECT_EQ(placed->last_input_seq, 3u);
  EXPECT_FALSE(world.InsertPlayer(body)) << "같은 번호는 두 번 넣지 않는다";
}

TEST(ArrivalSpotTest, ABlockedArrivalSpotNeverPutsThePlayerBackIntoTheCrossingZone) {
  // 기본값에서는 도착 자리가 막힐 수 없다(출입구 앞에는 지을 수 없고 노드는 도착 둘레를 피한다). 출입구 앞 비움을 0으로 해
  // 도착 자리 (150, 2500)에 집(발자국 x 50~350, y 2350~2650)을 놓는다. 가장 가까운 빈 자리를 고를 때 넘어가는 구역
  // (가장자리 50 cm 이하, 출입구 폭 안)은 건너뛰어야 한다. 안 그러면 (50, 2300)에 내려 다음 틱에 숲으로 되돌아간다.
  PlayConfig config;
  config.exit_front_clear_cm = 0.0f;
  Room room("000001", config);
  room.AddMember(1, "alice");
  ASSERT_NE(room.structures().Add(StructureType::kHouse, 200.0f, 2500.0f), 0u);
  ASSERT_FALSE(room.world(kFarmMapId).IsFree(config.exit_arrival_distance_cm, 2500.0f));
  ASSERT_TRUE(room.PlaceMember(1, kForest, config.map_width_cm - config.player_radius_cm, 2500.0f));
  room.TakeMapChanges();
  room.Step(kDt);
  ASSERT_EQ(MapOf(room, 1), kFarmMapId);
  const PlayerBody& body = BodyOf(room, 1);
  EXPECT_TRUE(room.world(kFarmMapId).IsFree(body.x, body.y));
  EXPECT_EQ(FindCrossingExit(Def(room, kFarmMapId), body.x, body.y, config.exit_cross_distance_cm), nullptr)
      << "도착 자리가 넘어가는 구역 안이다 @(" << body.x << ", " << body.y << ")";
  for (int i = 0; i < 5; ++i) room.Step(kDt);
  EXPECT_EQ(MapOf(room, 1), kFarmMapId) << "도착하자마자 되돌아가지 않는다";
  EXPECT_EQ(room.TakeMapChanges().size(), 1u);
}

// ============================================================ 8. 맵별 행동 규칙

TEST(MapRulesTest, GatheringANodeOfAnotherMapIsNodeNotFoundAndChangesNothing) {
  PlayConfig config;
  config.gather_range_cm = 100000.0f;
  Room room("000001", config);
  room.AddMember(1, "alice");
  ASSERT_TRUE(room.PlaceMember(1, kForest, 2500.0f, 2500.0f));
  const std::uint32_t rock = config.tree_count + 1;  // 채석장의 첫 노드
  const std::uint32_t hp_before = room.FindNode(rock)->hp;
  const GatherOutcome other = room.Gather(1, rock);
  EXPECT_EQ(other.status, GatherStatus::kNodeNotFound);
  EXPECT_EQ(room.FindNode(rock)->hp, hp_before);
  EXPECT_EQ(other.stone, 0u);
  EXPECT_FALSE(room.FindByClient(1)->has_gathered) << "쿨다운 기준도 바뀌지 않는다";
  EXPECT_EQ(room.Gather(1, 1).status, GatherStatus::kOk) << "내 맵의 나무는 바로 칠 수 있다";

  // 농장에서는 숲의 나무도 없는 노드다.
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 2500.0f, 2500.0f));
  EXPECT_EQ(room.Gather(1, 2).status, GatherStatus::kNodeNotFound);
  std::uint32_t found_map = 99;
  ASSERT_NE(room.FindNode(rock, &found_map), nullptr);
  EXPECT_EQ(found_map, kQuarry);
}

TEST(MapRulesTest, BuildingInTheForestOrQuarryIsOutOfZoneAfterTheRangeCheck) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  room.GrantResources(1, config.house_cost_wood, config.house_cost_stone);
  for (const std::uint32_t map : {kForest, kQuarry}) {
    ASSERT_TRUE(room.PlaceMember(1, map, 1000.0f, 1000.0f));
    EXPECT_EQ(room.Build(1, 0, 1000.0f, 1000.0f + config.build_range_cm + 100.0f).status, BuildStatus::kTooFar)
        << "판정 순서: 너무 멂이 먼저";
    EXPECT_EQ(room.Build(1, 0, 1300.0f, 1000.0f).status, BuildStatus::kOutOfZone);
  }
  EXPECT_EQ(room.structures().size(), 0u);
  EXPECT_EQ(room.FindByClient(1)->wood, config.house_cost_wood) << "거부되면 자원도 그대로";
}

TEST(MapRulesTest, TheWholeFarmMapIsBuildableExceptInFrontOfTheExits) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  room.GrantResources(1, config.house_cost_wood * 2, config.house_cost_stone * 2);
  // 옛 건설 구역(중앙 사방 1,200 cm) 밖의 모서리 근처에도 지을 수 있다.
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 600.0f, 1000.0f));
  EXPECT_EQ(room.Build(1, 0, 400.0f, 600.0f).status, BuildStatus::kOk);
  // 출입구 앞(서쪽 가장자리에서 300 cm, y 2,300~2,700)과 겹치면 막힌다.
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 700.0f, 2500.0f));
  EXPECT_EQ(room.Build(1, 0, 400.0f, 2500.0f).status, BuildStatus::kBlocked);
  EXPECT_EQ(room.structures().size(), 1u);
}

TEST(MapRulesTest, AHouseThatOnlyTouchesTheExitFrontIsAllowed) {
  PlayConfig config;
  config.build_grid_cm = 50.0f;  // 집 발자국(300 cm)의 반이 격자에 맞아야 정확히 닿는 자리에 놓인다
  float house_w = 0.0f;
  float house_h = 0.0f;
  StructureSet(config).FootprintOf(StructureType::kHouse, house_w, house_h);
  const MapExit exit{MapEdge::kWest, kForest, config.map_height_cm * 0.5f, config.exit_width_cm};
  const double front = config.exit_front_clear_cm;

  // x 방향으로 닿음: 집 왼쪽 변이 출입구 앞 오른쪽 변(x = 300)과 같다.
  {
    Room room("000001", config);
    room.AddMember(1, "alice");
    room.GrantResources(1, config.house_cost_wood * 2, config.house_cost_stone * 2);
    ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 900.0f, exit.center));
    const float touching_x = static_cast<float>(front + house_w * 0.5);
    EXPECT_EQ(room.Build(1, 0, touching_x - static_cast<float>(config.build_grid_cm), exit.center).status,
              BuildStatus::kBlocked)
        << "한 격자 더 가까우면 겹친다";
    EXPECT_EQ(room.Build(1, 0, touching_x, exit.center).status, BuildStatus::kOk) << "닿기만 하면 허용";
  }
  // y 방향으로 닿음: 집 위 변이 출입구 폭의 아래 끝(y = 2,300)과 같다.
  {
    Room room("000001", config);
    room.AddMember(1, "alice");
    room.GrantResources(1, config.house_cost_wood * 2, config.house_cost_stone * 2);
    ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 500.0f, 1900.0f));
    const float touching_y = static_cast<float>(exit.Low() - house_h * 0.5);
    EXPECT_EQ(room.Build(1, 0, 200.0f, touching_y + static_cast<float>(config.build_grid_cm)).status,
              BuildStatus::kBlocked);
    EXPECT_EQ(room.Build(1, 0, 200.0f, touching_y).status, BuildStatus::kOk);
  }
}

TEST(MapRulesTest, TheFarmsEastExitFrontIsBlockedTooAndTouchingItIsAllowed) {
  PlayConfig config;
  config.build_grid_cm = 50.0f;  // 집 발자국(300 cm)의 반이 격자에 맞아야 정확히 닿는 자리에 놓인다
  float house_w = 0.0f;
  float house_h = 0.0f;
  StructureSet(config).FootprintOf(StructureType::kHouse, house_w, house_h);
  Room room("000001", config);
  room.AddMember(1, "alice");
  room.GrantResources(1, config.house_cost_wood * 2, config.house_cost_stone * 2);
  const float y = config.map_height_cm * 0.5f;
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 4100.0f, y));
  // 집 오른쪽 변이 동쪽 출입구 앞의 왼쪽 변(x = 4,700)과 같으면 닿기만 한다.
  const float touching_x = config.map_width_cm - config.exit_front_clear_cm - house_w * 0.5f;
  EXPECT_EQ(room.Build(1, 0, touching_x + config.build_grid_cm, y).status, BuildStatus::kBlocked) << "한 격자 더 가까우면 겹친다";
  EXPECT_EQ(room.Build(1, 0, touching_x, y).status, BuildStatus::kOk) << "닿기만 하면 허용";
}

TEST(MapRulesTest, TheMapRulesSitWhereTheJudgementOrderPutsThem) {
  // 채집: 잠듦 -> 노드 없음(다른 맵 포함) -> 고갈 -> 너무 멂. 건설: 너무 멂 -> 구역 밖(건설할 수 없는 맵 포함) -> 겹침 -> 자원 부족.
  {
    const PlayConfig config;  // 채집 허용 거리 200 cm
    Room room("000001", config);
    room.AddMember(1, "alice");
    const std::uint32_t rock = config.tree_count + 1;
    const ResourceNode* node = room.FindNode(rock);
    ASSERT_NE(node, nullptr);
    const float far_x = node->x > 2500.0f ? node->x - 1000.0f : node->x + 1000.0f;
    ASSERT_TRUE(room.PlaceMember(1, kQuarry, far_x, node->y));
    EXPECT_EQ(room.Gather(1, rock).status, GatherStatus::kTooFar) << "채석장에서는 멀어서 거부된다";
    ASSERT_TRUE(room.PlaceMember(1, kForest, far_x, node->y));
    EXPECT_EQ(room.Gather(1, rock).status, GatherStatus::kNodeNotFound) << "다른 맵의 노드는 너무 멂보다 먼저 노드 없음";

    // 잠든 사람(농장의 시작 집 앞): 다른 맵의 노드보다 잠듦이 먼저.
    ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, config.farmhouse_x_cm,
                                 config.farmhouse_y_cm - config.farmhouse_height_cm * 0.5f - 50.0f));
    ASSERT_EQ(room.Sleep(1, true).status, SleepStatus::kOk);
    EXPECT_EQ(room.Gather(1, 1).status, GatherStatus::kSleeping);
    ASSERT_EQ(room.Sleep(1, false).status, SleepStatus::kOk);

    // 숲의 동쪽 출입구 앞(겹침)이고 자원도 없지만, 건설할 수 없는 맵이 먼저다.
    ASSERT_TRUE(room.PlaceMember(1, kForest, 4300.0f, 2500.0f));
    EXPECT_EQ(room.Build(1, 0, 4600.0f, 2500.0f).status, BuildStatus::kOutOfZone) << "겹침, 자원 부족보다 먼저";
  }
  {
    PlayConfig config;
    config.gather_range_cm = 100000.0f;
    config.gather_cooldown_ticks = 0;
    config.rock_hp = 1;
    Room room("000001", config);
    room.AddMember(1, "alice");
    const std::uint32_t rock = config.tree_count + 1;
    ASSERT_TRUE(room.PlaceMember(1, kQuarry, 2500.0f, 2500.0f));
    ASSERT_EQ(room.Gather(1, rock).status, GatherStatus::kOk);
    ASSERT_EQ(room.Gather(1, rock).status, GatherStatus::kNodeDepleted);
    ASSERT_TRUE(room.PlaceMember(1, kForest, 2500.0f, 2500.0f));
    EXPECT_EQ(room.Gather(1, rock).status, GatherStatus::kNodeNotFound) << "고갈된 다른 맵의 노드도 노드 없음";
  }
}

TEST(MapRulesTest, OnlyTheFarmHasAPlaceToSleep) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  const float by_the_house_y = config.farmhouse_y_cm - config.farmhouse_height_cm * 0.5f - 50.0f;
  // 같은 좌표라도 숲에서는 잘 곳이 없다.
  ASSERT_TRUE(room.PlaceMember(1, kForest, config.farmhouse_x_cm, by_the_house_y));
  EXPECT_EQ(room.Sleep(1, true).status, SleepStatus::kTooFar);
  EXPECT_FALSE(room.IsSleeping(1));
  EXPECT_FALSE(room.CanSleepAt(kForest, config.farmhouse_x_cm, by_the_house_y));
  EXPECT_TRUE(room.CanSleepAt(kFarmMapId, config.farmhouse_x_cm, by_the_house_y));
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, config.farmhouse_x_cm, by_the_house_y));
  EXPECT_EQ(room.Sleep(1, true).status, SleepStatus::kOk);
}

TEST(MapRulesTest, PlayersOfOtherMapsDoNotBlockABuildingSpot) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  room.AddMember(2, "bob");
  room.GrantResources(1, config.house_cost_wood, config.house_cost_stone);
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, 1000.0f, 1000.0f));
  ASSERT_TRUE(room.PlaceMember(2, kForest, 1300.0f, 1000.0f));  // 숲의 같은 좌표에 서 있다
  EXPECT_EQ(room.Build(1, 0, 1300.0f, 1000.0f).status, BuildStatus::kOk);
}

// ============================================================ 9. 밤 정산

TEST(MapNightTest, EveryoneWakesOnTheFarmAtTheirSlotAndOnlyMovedPeopleAreReported) {
  const PlayConfig config;
  Room room("000001", config);
  for (std::uint64_t c = 1; c <= 4; ++c) room.AddMember(c, "p" + std::to_string(c));
  // 맵이 바뀌지 않는 사람이 보는 기준: 같은 칸의 아침 위치.
  float spawn_x[5] = {};
  float spawn_y[5] = {};
  for (std::uint64_t c = 1; c <= 4; ++c) {
    spawn_x[c] = BodyOf(room, c).x;
    spawn_y[c] = BodyOf(room, c).y;
  }
  ASSERT_TRUE(room.PlaceMember(2, kForest, 1000.0f, 1000.0f));
  ASSERT_TRUE(room.PlaceMember(3, kQuarry, 4000.0f, 4000.0f));
  ASSERT_TRUE(room.PlaceMember(4, kFarmMapId, 300.0f, 300.0f));
  ASSERT_EQ(room.ApplyInput(2, 5, 0.0f, 1.0f), InputResult::kApplied);
  room.Step(kDt);
  room.TakeMapChanges();

  const NightReport report = room.RunNight(room.tick(), true);
  EXPECT_EQ(report.day, 2u);
  for (std::uint64_t c = 1; c <= 4; ++c) {
    EXPECT_EQ(MapOf(room, c), kFarmMapId) << c;
    EXPECT_FLOAT_EQ(BodyOf(room, c).x, spawn_x[c]) << c;
    EXPECT_FLOAT_EQ(BodyOf(room, c).y, spawn_y[c]) << c;
    EXPECT_EQ(BodyOf(room, c).dir_x, 0.0f);
    EXPECT_EQ(BodyOf(room, c).dir_y, 0.0f);
    EXPECT_FALSE(room.IsSleeping(c));
  }
  EXPECT_EQ(BodyOf(room, 2).last_input_seq, 5u) << "입력 번호는 그대로";
  EXPECT_EQ(room.world(kFarmMapId).players().size(), 4u);
  EXPECT_TRUE(room.world(kForest).players().empty());
  EXPECT_TRUE(room.world(kQuarry).players().empty());
  const auto changes = room.TakeMapChanges();
  ASSERT_EQ(changes.size(), 2u) << "맵이 바뀐 사람(2, 3)만";
  EXPECT_EQ(changes[0].player_id, room.FindByClient(2)->player_id);
  EXPECT_EQ(changes[0].from_map_id, kForest);
  EXPECT_EQ(changes[0].to_map_id, kFarmMapId);
  EXPECT_FALSE(changes[0].through_exit);
  EXPECT_EQ(changes[1].player_id, room.FindByClient(3)->player_id);
  EXPECT_EQ(changes[1].from_map_id, kQuarry);
}

TEST(MapNightTest, TheNightRespawnsDepletedNodesOnEveryMapClearOfTheExits) {
  PlayConfig config;
  config.gather_range_cm = 100000.0f;
  config.gather_cooldown_ticks = 0;
  Room room("000001", config);
  room.AddMember(1, "alice");
  // 숲의 나무 하나와 채석장의 돌 하나를 고갈시킨다.
  ASSERT_TRUE(room.PlaceMember(1, kForest, 2500.0f, 2500.0f));
  for (std::uint32_t i = 0; i < config.tree_hp; ++i) ASSERT_EQ(room.Gather(1, 3).status, GatherStatus::kOk);
  ASSERT_TRUE(room.PlaceMember(1, kQuarry, 2500.0f, 2500.0f));
  const std::uint32_t rock = config.tree_count + 4;
  for (std::uint32_t i = 0; i < config.rock_hp; ++i) ASSERT_EQ(room.Gather(1, rock).status, GatherStatus::kOk);
  ASSERT_EQ(room.FindNode(3)->hp, 0u);
  ASSERT_EQ(room.FindNode(rock)->hp, 0u);
  room.resources(kForest).TakeChanges();
  room.resources(kQuarry).TakeChanges();

  const NightReport report = room.RunNight(room.tick(), true);
  EXPECT_EQ(report.respawned, 2u);
  EXPECT_EQ(room.FindNode(3)->hp, config.tree_hp);
  EXPECT_EQ(room.FindNode(rock)->hp, config.rock_hp);
  EXPECT_EQ(room.resources(kForest).TakeChanges().size(), 1u) << "바뀐 노드는 그 맵의 변화로 모인다";
  EXPECT_EQ(room.resources(kQuarry).TakeChanges().size(), 1u);
  ExpectNodesClearOfExits(config, room, kForest);
  ExpectNodesClearOfExits(config, room, kQuarry);
}

TEST(MapNightTest, RespawnedNodesStayClearOfTheExitsOverManyNights) {
  PlayConfig config;
  config.gather_range_cm = 100000.0f;
  config.gather_cooldown_ticks = 0;
  config.tree_hp = 1;
  config.rock_hp = 1;
  Room room("000001", config);
  room.AddMember(1, "alice");
  for (int night = 0; night < 10; ++night) {
    for (const std::uint32_t map : {kForest, kQuarry}) {
      ASSERT_TRUE(room.PlaceMember(1, map, 2500.0f, 2500.0f));
      std::vector<std::uint32_t> ids;
      for (const ResourceNode& node : room.resources(map).nodes()) ids.push_back(node.id);
      for (const std::uint32_t id : ids) ASSERT_EQ(room.Gather(1, id).status, GatherStatus::kOk);
    }
    room.Step(kDt);
    room.RunNight(room.tick(), true);
    ExpectNodesClearOfExits(config, room, kForest);
    ExpectNodesClearOfExits(config, room, kQuarry);
  }
}

TEST(MapNightTest, EveryoneLeavesTheForestBeforeItsNodesRespawnSoTheirNightSpotsAreFree) {
  // 5.4: 3) 모두 농장 맵으로 옮긴 뒤 4) 재생. 밤에 숲에 서 있던 자리도 재생 자리가 될 수 있다(그 사람은 이미 농장에 있다).
  // 기준 방(사람이 농장에서 밤을 맞음)에서 숲의 1번 나무가 되살아나는 자리를 구하고, 같은 틱에 사람이 숲의 그 자리에
  // 서 있던 방에서도 같은 자리에 되살아나야 한다. 재생이 옮기기보다 먼저면 그 사람 몸을 피해 다른 자리로 간다.
  PlayConfig config;
  config.gather_range_cm = 100000.0f;
  config.tree_hp = 1;
  const std::uint32_t tree = 1;

  Room reference("000001", config);
  reference.AddMember(1, "alice");
  ASSERT_TRUE(reference.PlaceMember(1, kForest, 2500.0f, 2500.0f));
  ASSERT_EQ(reference.Gather(1, tree).status, GatherStatus::kOk);
  ASSERT_TRUE(reference.PlaceMember(1, kFarmMapId, 2500.0f, 2500.0f));
  reference.Step(kDt);
  ASSERT_EQ(reference.RunNight(reference.tick(), true).respawned, 1u);
  const ResourceNode spot = *reference.FindNode(tree);

  Room room("000002", config);
  room.AddMember(1, "alice");
  ASSERT_TRUE(room.PlaceMember(1, kForest, 2500.0f, 2500.0f));
  ASSERT_EQ(room.Gather(1, tree).status, GatherStatus::kOk);
  ASSERT_TRUE(room.PlaceMember(1, kForest, spot.x, spot.y));
  ASSERT_FLOAT_EQ(BodyOf(room, 1).x, spot.x);
  ASSERT_FLOAT_EQ(BodyOf(room, 1).y, spot.y);
  room.Step(kDt);
  ASSERT_EQ(room.tick(), reference.tick());
  ASSERT_EQ(room.RunNight(room.tick(), true).respawned, 1u);
  EXPECT_EQ(MapOf(room, 1), kFarmMapId);
  EXPECT_EQ(room.FindNode(tree)->x, spot.x) << "밤에 숲에 있던 몸을 피하지 않는다";
  EXPECT_EQ(room.FindNode(tree)->y, spot.y);
}

TEST(MapNightTest, TheDayRetryRunsOnEveryMapAndAvoidsThePlayersOfThatMap) {
  // 5.5의 4) 낮 재생 재시도는 모든 맵에서 돌고, 재생 자리는 그 맵에 있는 사람의 몸을 피한다(다른 맵 사람은 상관없다).
  PlayConfig config;
  config.gather_range_cm = 100000.0f;
  config.tree_hp = 1;
  SpotBlockers everywhere;  // 밤 재생이 자리를 못 찾게 해 낮의 재시도로 넘긴다
  everywhere.rects.push_back(Rect{2500.0, 2500.0, 5000.0, 5000.0});
  const auto prepare = [&](Room& room) {
    room.AddMember(1, "alice");
    ASSERT_TRUE(room.PlaceMember(1, kForest, 2500.0f, 2500.0f));
    ASSERT_EQ(room.Gather(1, 1).status, GatherStatus::kOk);
    ASSERT_EQ(room.resources(kForest).RespawnAllDepleted(room.tick(), everywhere), 0u);
  };
  const auto retry = [&](Room& room) {
    std::uint32_t revived = 0;
    for (std::uint32_t i = 0; i <= config.respawn_retry_ticks && revived == 0; ++i) {
      room.Step(kDt);
      revived = room.AdvanceResources(room.tick());
    }
    return revived;
  };

  Room reference("000001", config);
  prepare(reference);
  ASSERT_TRUE(reference.PlaceMember(1, kFarmMapId, 4000.0f, 1000.0f));
  ASSERT_EQ(retry(reference), 1u) << "숲의 재시도도 낮 동안 돈다";
  const ResourceNode spot = *reference.FindNode(1);
  ASSERT_GT(spot.hp, 0u);

  Room room("000002", config);
  prepare(room);
  ASSERT_TRUE(room.PlaceMember(1, kForest, spot.x, spot.y));  // 재시도 자리에 숲의 사람이 서 있다
  ASSERT_EQ(retry(room), 1u);
  const PlayerBody& body = BodyOf(room, 1);
  const ResourceNode& node = *room.FindNode(1);
  EXPECT_GE(std::hypot(static_cast<double>(node.x) - body.x, static_cast<double>(node.y) - body.y),
            static_cast<double>(config.player_radius_cm) + config.node_collision_radius_cm)
      << "숲의 사람 몸 위에 되살아났다 @(" << node.x << ", " << node.y << ")";
}

TEST(MapNightTest, TheSameStateGivesTheSameNightOnEveryMap) {
  PlayConfig config;
  config.gather_range_cm = 100000.0f;
  config.gather_cooldown_ticks = 0;
  const auto play = [&](Room& room) {
    room.AddMember(1, "alice");
    room.AddMember(2, "bob");
    ASSERT_TRUE(room.PlaceMember(1, kForest, 1200.0f, 1300.0f));
    ASSERT_TRUE(room.PlaceMember(2, kQuarry, 3700.0f, 900.0f));
    for (std::uint32_t i = 0; i < config.tree_hp; ++i) room.Gather(1, 5);
    for (std::uint32_t i = 0; i < config.rock_hp; ++i) room.Gather(2, config.tree_count + 7);
    for (int i = 0; i < 13; ++i) room.Step(kDt);
    room.RunNight(room.tick(), true);
  };
  Room a("000001", config);
  Room b("000002", config);
  play(a);
  play(b);
  for (std::uint32_t map = 0; map < a.map_count(); ++map) {
    const auto& na = a.resources(map).nodes();
    const auto& nb = b.resources(map).nodes();
    ASSERT_EQ(na.size(), nb.size());
    for (std::size_t i = 0; i < na.size(); ++i) {
      EXPECT_EQ(na[i].x, nb[i].x);
      EXPECT_EQ(na[i].y, nb[i].y);
      EXPECT_EQ(na[i].hp, nb[i].hp);
    }
  }
}

TEST(MapNightTest, ACrossingInTheSameTickAsTheNightIsReportedThenUndone) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  ASSERT_TRUE(room.PlaceMember(1, kFarmMapId, config.player_radius_cm, config.map_height_cm * 0.5f));
  room.TakeMapChanges();
  room.Step(kDt);  // 넘어간다
  room.RunNight(room.tick(), true);
  const auto changes = room.TakeMapChanges();
  ASSERT_EQ(changes.size(), 2u);
  EXPECT_EQ(changes[0].to_map_id, kForest);
  EXPECT_TRUE(changes[0].through_exit);
  EXPECT_EQ(changes[1].to_map_id, kFarmMapId);
  EXPECT_FALSE(changes[1].through_exit);
  EXPECT_EQ(MapOf(room, 1), kFarmMapId);
}

// ============================================================ 11. 견고함 (Room 수준)

TEST(MapRobustnessTest, LeavingFromAnotherMapRemovesTheBodyFromThatMap) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  room.AddMember(2, "bob");
  ASSERT_TRUE(room.PlaceMember(2, kQuarry, 2500.0f, 2500.0f));
  ASSERT_TRUE(room.RemoveMember(2).removed);
  EXPECT_TRUE(room.world(kQuarry).players().empty());
  room.Step(kDt);  // 지워진 사람의 맵 이동 판정은 없다
  EXPECT_TRUE(room.world(kQuarry).players().empty());
  EXPECT_EQ(room.world(kFarmMapId).players().size(), 1u);
}

TEST(MapRobustnessTest, PlaceMemberRejectsUnknownMapsClientsAndNonFiniteCoordinates) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  EXPECT_FALSE(room.PlaceMember(1, 3, 100.0f, 100.0f));
  EXPECT_FALSE(room.PlaceMember(9, kForest, 100.0f, 100.0f));
  EXPECT_FALSE(room.PlaceMember(1, kForest, std::nanf(""), 100.0f));
  EXPECT_EQ(MapOf(room, 1), kFarmMapId);
}

TEST(MapRobustnessTest, NonFiniteInputsAreStillRejectedOnEveryMap) {
  const PlayConfig config;
  Room room("000001", config);
  room.AddMember(1, "alice");
  ASSERT_TRUE(room.PlaceMember(1, kForest, 4900.0f, 2500.0f));
  EXPECT_EQ(room.ApplyInput(1, 1, std::nanf(""), 0.0f), InputResult::kInvalid);
  for (int i = 0; i < 5; ++i) room.Step(kDt);
  EXPECT_TRUE(std::isfinite(BodyOf(room, 1).x));
}

}  // namespace
}  // namespace game::play
