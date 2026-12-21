#include "play/room.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace game::play {

MapRuntime::MapRuntime(const PlayConfig& config, MapDef map, std::uint32_t first_node_id)
    : def(std::move(map)),
      landmarks(MakeLandmarks(config, def)),
      world(config),
      resources(config, ResourceField::MakeLayout(config, def, first_node_id)),
      structures(config) {
  if (!config.bench_no_collision) {
    world.AttachObstacles(&resources, &structures);
    std::vector<Rect> fixed;
    for (const Landmark& landmark : landmarks) {
      fixed.push_back(landmark.Footprint());
    }
    world.SetFixedObstacles(std::move(fixed));
  }
}

Room::Room(std::string code, const PlayConfig& config) : code_(std::move(code)), config_(config) {
  // 맵마다 실행 상태를 만든다. 노드 번호는 맵 번호 순서로 이어진다(숲 1~30, 채석장 31~50).
  std::uint32_t next_node_id = 1;
  for (MapDef& def : MakeMaps(config_)) {
    maps_.push_back(std::make_unique<MapRuntime>(config_, std::move(def), next_node_id));
    next_node_id += static_cast<std::uint32_t>(maps_.back()->resources.nodes().size());
  }
  StructureSet& farm_structures = structures();

  // 부하 측정 전용: 완공된 집을 미리 놓는다(건설 구역 안, 서로 겹치지 않는 격자, 시작 위치를 피함).
  // 줄 y = 1450, 1850, 3150, 3550 (시작 위치와 사람이 돌아다니는 중앙 줄을 비운다), 칸 x = 1450 + 400 * i (i < 5).
  if (config_.bench_prebuilt_structures > 0) {
    const float rows[] = {1450.0f, 1850.0f, 3150.0f, 3550.0f};
    std::uint32_t placed = 0;
    for (const float y : rows) {
      for (int i = 0; i < 5 && placed < config_.bench_prebuilt_structures && placed < 20; ++i, ++placed) {
        farm_structures.Add(StructureType::kHouse, 1450.0f + 400.0f * static_cast<float>(i), y);
      }
    }
    farm_structures.CompleteAll(0);  // 모두 완공 상태로
    farm_structures.TakeChanges();                 // 입장 알림에는 방 상태로 실리므로 틱 알림은 필요 없다
  }
}

bool Room::HasNickname(std::string_view nickname) const {
  return std::any_of(members_.begin(), members_.end(),
                     [nickname](const Member& member) { return member.nickname == nickname; });
}

const Member* Room::FindByClient(std::uint64_t client_id) const {
  for (const auto& member : members_) {
    if (member.client_id == client_id) return &member;
  }
  return nullptr;
}

const Member* Room::FindByPlayer(std::uint32_t player_id) const {
  for (const auto& member : members_) {
    if (member.player_id == player_id) return &member;
  }
  return nullptr;
}

// 비어 있는 가장 작은 칸 번호. 누가 나가면 그 칸이 비므로 새로 들어온 사람이 이어서 쓴다.
std::uint32_t Room::LowestFreeSlot() const {
  for (std::uint32_t slot = 0;; ++slot) {
    const bool used = std::any_of(members_.begin(), members_.end(),
                                  [slot](const Member& member) { return member.slot == slot; });
    if (!used) return slot;
  }
}

std::uint32_t Room::AddMember(std::uint64_t client_id, std::string nickname) {
  Member member;
  member.client_id = client_id;
  member.player_id = next_player_id_++;
  member.nickname = std::move(nickname);
  member.slot = LowestFreeSlot();

  member.map_id = kFarmMapId;  // 들어오면 농장 맵의 시작 칸에 선다
  world(kFarmMapId).AddPlayer(member.player_id, member.slot);
  if (members_.empty()) {
    host_player_id_ = member.player_id;  // 첫 사람이 방장
  }
  const std::uint32_t player_id = member.player_id;
  members_.push_back(std::move(member));
  return player_id;
}

Room::RemoveResult Room::RemoveMember(std::uint64_t client_id) {
  RemoveResult result;
  const auto it = std::find_if(members_.begin(), members_.end(),
                               [client_id](const Member& member) { return member.client_id == client_id; });
  if (it == members_.end()) {
    return result;
  }

  result.removed = true;
  result.member = *it;
  maps_[it->map_id]->world.RemovePlayer(it->player_id);
  members_.erase(it);

  if (result.member.player_id == host_player_id_) {
    if (members_.empty()) {
      host_player_id_ = 0;
    } else {
      host_player_id_ = members_.front().player_id;  // 먼저 들어온 사람
      result.host_changed = true;
    }
  }
  return result;
}

bool Room::RestoreStructure(std::uint32_t structure_id, std::uint32_t type, float x, float y, bool complete) {
  if (type != static_cast<std::uint32_t>(StructureType::kHouse)) {
    return false;
  }
  const std::uint32_t id = structures().Restore(static_cast<StructureType>(type), x, y,
                                                complete ? StructureState::kComplete : StructureState::kBuilding,
                                                tick_);
  return id != 0 && id == structure_id;
}

bool Room::SetInventory(std::uint64_t client_id, std::uint32_t wood, std::uint32_t stone) {
  for (Member& member : members_) {
    if (member.client_id == client_id) {
      member.wood = wood;
      member.stone = stone;
      return true;
    }
  }
  return false;
}

GatherOutcome Room::Gather(std::uint64_t client_id, std::uint32_t node_id) {
  GatherOutcome outcome;
  const auto it = std::find_if(members_.begin(), members_.end(),
                               [client_id](const Member& member) { return member.client_id == client_id; });
  if (it == members_.end()) {
    outcome.status = GatherStatus::kNotInRoom;
    return outcome;
  }
  Member& member = *it;
  outcome.wood = member.wood;
  outcome.stone = member.stone;

  MapRuntime& map = MapOf(member);
  const PlayerBody* body = map.world.Find(member.player_id);
  if (body == nullptr) {
    outcome.status = GatherStatus::kNotInRoom;  // 일어나지 않아야 하는 불일치
    return outcome;
  }
  if (member.sleeping) {
    outcome.status = GatherStatus::kSleeping;
    return outcome;
  }
  // 내가 있는 맵의 노드만 본다. 다른 맵의 노드 번호는 이 맵의 번호 범위 밖이라 "노드 없음"이다.
  switch (map.resources.Check(node_id, body->x, body->y)) {
    case NodeCheck::kNotFound:
      outcome.status = GatherStatus::kNodeNotFound;
      return outcome;
    case NodeCheck::kDepleted:
      outcome.status = GatherStatus::kNodeDepleted;
      return outcome;
    case NodeCheck::kTooFar:
      outcome.status = GatherStatus::kTooFar;
      return outcome;
    case NodeCheck::kOk:
      break;
  }

  // 쿨다운: 받아들여진 마지막 채집으로부터 gather_cooldown_ticks 틱이 지나야 한다(차이가 같으면 허용).
  const std::uint64_t tick = tick_;
  if (member.has_gathered && tick - member.last_gather_tick < config_.gather_cooldown_ticks) {
    outcome.status = GatherStatus::kCooldown;
    return outcome;
  }

  const ResourceKind kind = map.resources.Hit(node_id);
  member.has_gathered = true;
  member.last_gather_tick = tick;
  if (kind == ResourceKind::kTree) {
    ++member.wood;
  } else {
    ++member.stone;
  }
  outcome.status = GatherStatus::kOk;
  outcome.wood = member.wood;
  outcome.stone = member.stone;
  return outcome;
}

SpotBlockers Room::MakeSpotBlockers(std::uint32_t map_id) const {
  // 재생 자리를 피할 것(그 맵의 것만): 구조물 발자국(건설 중인 것도 포함), 고정 물체(시작 집), 플레이어 몸(노드 반지름을
  // 더해 서 있는 자리에 나타나지 않게).
  const MapRuntime& map = *maps_.at(map_id);
  SpotBlockers blockers;
  blockers.rects.reserve(map.structures.structures().size() + map.landmarks.size());
  for (const Structure& structure : map.structures.structures()) {
    blockers.rects.push_back(structure.Footprint());
  }
  for (const Landmark& landmark : map.landmarks) {
    blockers.rects.push_back(landmark.Footprint());
  }
  const double player_reach = static_cast<double>(config_.player_radius_cm) + config_.node_collision_radius_cm;
  blockers.circles.reserve(map.world.players().size());
  for (const PlayerBody& body : map.world.players()) {
    blockers.circles.push_back(SpotBlockers::Circle{static_cast<double>(body.x), static_cast<double>(body.y), player_reach});
  }
  return blockers;
}

std::uint32_t Room::AdvanceResources(std::uint64_t tick) {
  std::uint32_t revived = 0;
  for (std::uint32_t map_id = 0; map_id < maps_.size(); ++map_id) {
    ResourceField& resources = maps_[map_id]->resources;
    if (resources.depleted_count() == 0) {
      continue;  // 고갈된 노드가 없으면 막을 것을 모을 필요도 없다(대부분의 틱)
    }
    revived += resources.Advance(tick, MakeSpotBlockers(map_id));
  }
  return revived;
}

Member* Room::FindMutableByClient(std::uint64_t client_id) {
  for (auto& member : members_) {
    if (member.client_id == client_id) return &member;
  }
  return nullptr;
}

InputResult Room::ApplyInput(std::uint64_t client_id, std::uint32_t sequence, float dir_x, float dir_y) {
  const Member* member = FindByClient(client_id);
  if (member == nullptr) {
    return InputResult::kUnknownPlayer;
  }
  if (member->sleeping) {
    return InputResult::kSleeping;  // 잠든 동안의 입력은 통째로 무시한다(입력 번호도 올리지 않는다)
  }
  return MapOf(*member).world.SetInput(member->player_id, sequence, dir_x, dir_y);
}

// ---------------------------------------------------------------- 하루와 잠 (docs/content-day.md)

bool Room::CanSleepAt(std::uint32_t map_id, float x, float y) const {
  if (!HasMap(map_id)) {
    return false;
  }
  const MapRuntime& map = *maps_[map_id];
  const double range = static_cast<double>(config_.sleep_range_cm);
  const auto near = [&](const Rect& rect) {
    // 점에서 직사각형까지의 최단 거리(안에 있으면 0). 경계 포함.
    const double dx = std::max(std::abs(static_cast<double>(x) - rect.cx) - rect.hw, 0.0);
    const double dy = std::max(std::abs(static_cast<double>(y) - rect.cy) - rect.hh, 0.0);
    return dx * dx + dy * dy <= range * range;
  };
  // 잘 곳(시작 집, 완공된 집)은 농장 맵에만 있다. 다른 맵에는 둘 다 없으므로 항상 false다.
  for (const Landmark& landmark : map.landmarks) {
    if (landmark.kind == LandmarkKind::kFarmhouse && near(landmark.Footprint())) {
      return true;
    }
  }
  for (const Structure& structure : map.structures.structures()) {
    if (structure.state == StructureState::kComplete && near(structure.Footprint())) {
      return true;  // 건설 중인 집 앞에서는 잘 수 없다
    }
  }
  return false;
}

SleepOutcome Room::Sleep(std::uint64_t client_id, bool sleep) {
  SleepOutcome outcome;
  Member* member = FindMutableByClient(client_id);
  if (member == nullptr) {
    outcome.status = SleepStatus::kNotInRoom;
    return outcome;
  }
  outcome.sleeping = member->sleeping;
  if (member->sleeping == sleep) {
    outcome.status = SleepStatus::kOk;  // 이미 그 상태다. 성공으로 답하고 아무것도 바꾸지 않는다
    return outcome;
  }
  if (sleep) {
    World& world = MapOf(*member).world;
    const PlayerBody* body = world.Find(member->player_id);
    if (body == nullptr || !CanSleepAt(member->map_id, body->x, body->y)) {
      outcome.status = SleepStatus::kTooFar;
      return outcome;
    }
    world.Stop(member->player_id);
  }
  member->sleeping = sleep;
  outcome.status = SleepStatus::kOk;
  outcome.sleeping = sleep;
  outcome.changed = true;
  return outcome;
}

bool Room::IsSleeping(std::uint64_t client_id) const {
  const Member* member = FindByClient(client_id);
  return member != nullptr && member->sleeping;
}

std::vector<std::uint32_t> Room::SleepingPlayerIds() const {
  std::vector<std::uint32_t> ids;
  for (const Member& member : members_) {
    if (member.sleeping) ids.push_back(member.player_id);
  }
  return ids;
}

bool Room::TakeSleepChange(std::vector<std::uint32_t>& out) {
  std::vector<std::uint32_t> now = SleepingPlayerIds();
  if (now == reported_sleepers_) {
    return false;
  }
  reported_sleepers_ = now;
  out = std::move(now);
  return true;
}

std::uint64_t Room::DayElapsed() const {
  const std::int64_t elapsed = static_cast<std::int64_t>(tick_) - day_start_tick_;
  return elapsed < 0 ? 0 : static_cast<std::uint64_t>(elapsed);
}

std::uint32_t Room::GameMinute() const {
  const std::uint64_t per_minute = config_.ticks_per_game_minute == 0 ? 1 : config_.ticks_per_game_minute;
  return config_.day_start_minute + static_cast<std::uint32_t>(DayElapsed() / per_minute);
}

NightTrigger Room::ShouldEndDay(std::uint64_t tick) const {
  if (!members_.empty() &&
      std::all_of(members_.begin(), members_.end(), [](const Member& member) { return member.sleeping; })) {
    return NightTrigger::kAllAsleep;
  }
  const std::int64_t elapsed = static_cast<std::int64_t>(tick) - day_start_tick_;
  if (elapsed >= 0 && static_cast<std::uint64_t>(elapsed) >= config_.DayLengthTicks()) {
    return NightTrigger::kForced;
  }
  return NightTrigger::kNone;
}

NightReport Room::RunNight(std::uint64_t tick, bool forced) {
  NightReport report;
  report.forced = forced;
  if (forced) {
    // 02:00: 깨어 있는 사람도 그 자리에서 강제로 잠든다(벌칙 없음). 아래 3)에서 모두 깨어나므로 밖에서 보이는 차이는 없다.
    for (Member& member : members_) member.sleeping = true;
  }

  // 1) 완공: 농장 맵의 건설 중인 모든 집
  report.completed = structures().CompleteAll(tick);

  // 2) (조각 3~5 자리) 작물 성장, 스프링클러 물 주기, 물 마름, 출하 판매. docs/content-day.md 5.4.
  //    이 조각에서는 비워 둔다.

  // 3) 깨우기와 아침 위치: 재생(4)보다 먼저 한다. 재생 자리가 플레이어 몸을 피하는데 그 기준이 아침 위치여야 한다.
  //    입력 번호(last_input_seq)는 그대로 둔다. 어느 맵에 있었든 농장 맵으로 옮긴다(맵이 바뀐 사람은 맵 이동으로 기록).
  for (Member& member : members_) {
    member.sleeping = false;
    if (member.map_id != kFarmMapId) {
      PlayerBody body;
      if (maps_[member.map_id]->world.ExtractPlayer(member.player_id, body)) {
        // 자리는 바로 아래 MoveToSpawn이 정한다. 넣을 때는 시작 칸 자리를 쓴다(엉뚱한 곳의 빈 자리를 찾지 않게).
        body.x = config_.map_width_cm * 0.5f;
        body.y = config_.map_height_cm * 0.5f;
        maps_[kFarmMapId]->world.InsertPlayer(body);
      }
      map_changes_.push_back(MapChange{member.player_id, member.map_id, kFarmMapId, false});
      member.map_id = kFarmMapId;
    }
    maps_[kFarmMapId]->world.MoveToSpawn(member.player_id, member.slot);
  }

  // 4) 재생: 모든 맵의 고갈된 노드(맵 번호 순서). 자리를 못 찾은 노드는 낮 동안 respawn_retry_ticks마다 다시 찾는다.
  for (std::uint32_t map_id = 0; map_id < maps_.size(); ++map_id) {
    report.respawned += maps_[map_id]->resources.RespawnAllDepleted(tick, MakeSpotBlockers(map_id));
  }

  // 5) 날 넘김
  ++day_;
  day_start_tick_ = static_cast<std::int64_t>(tick);
  report.day = day_;
  // 6) 알림과 저장은 GameService가 한다.
  return report;
}

bool Room::RestoreClock(std::uint32_t day, std::uint64_t elapsed_ticks) {
  const std::uint64_t length = config_.DayLengthTicks();
  bool clamped = false;
  if (elapsed_ticks > length) {
    elapsed_ticks = length;  // 설정이 바뀌었거나 값이 잘못되었다. 다음 틱에 강제 정산된다
    clamped = true;
  }
  day_ = day == 0 ? 1 : day;
  day_start_tick_ = static_cast<std::int64_t>(tick_) - static_cast<std::int64_t>(elapsed_ticks);
  return clamped;
}

bool Room::GrantResources(std::uint64_t client_id, std::uint32_t wood, std::uint32_t stone) {
  const auto it = std::find_if(members_.begin(), members_.end(),
                               [client_id](const Member& member) { return member.client_id == client_id; });
  if (it == members_.end()) {
    return false;
  }
  it->wood += wood;
  it->stone += stone;
  return true;
}

BuildOutcome Room::Build(std::uint64_t client_id, std::uint32_t structure_type, float x, float y) {
  BuildOutcome outcome;
  const auto it = std::find_if(members_.begin(), members_.end(),
                               [client_id](const Member& member) { return member.client_id == client_id; });
  if (it == members_.end()) {
    outcome.status = BuildStatus::kNotInRoom;
    return outcome;
  }
  Member& member = *it;
  outcome.wood = member.wood;
  outcome.stone = member.stone;

  MapRuntime& map = MapOf(member);
  const PlayerBody* body = map.world.Find(member.player_id);
  if (body == nullptr) {
    outcome.status = BuildStatus::kNotInRoom;  // 일어나지 않아야 하는 불일치
    return outcome;
  }
  if (member.sleeping) {
    outcome.status = BuildStatus::kSleeping;
    return outcome;
  }

  // 종류와 상한
  const StructureType type = StructureType::kHouse;
  if (structure_type != static_cast<std::uint32_t>(type)) {
    outcome.status = BuildStatus::kInvalidType;
    return outcome;
  }
  StructureSet& farm_structures = structures();  // 구조물 번호와 상한은 방(농장 맵) 하나다
  if (farm_structures.size() >= config_.max_structures) {
    outcome.status = BuildStatus::kLimit;
    return outcome;
  }

  // 좌표가 유한하지 않거나 맵보다 훨씬 크면 격자로 맞추기 전에 막는다(맵 밖이라 어차피 지을 수 없다).
  const double limit = 1.0e9;
  if (!std::isfinite(x) || !std::isfinite(y) || std::abs(static_cast<double>(x)) > limit ||
      std::abs(static_cast<double>(y)) > limit) {
    outcome.status = BuildStatus::kBlocked;
    return outcome;
  }

  // 격자 중심으로 맞춘다.
  float width = 0.0f;
  float height = 0.0f;
  farm_structures.FootprintOf(type, width, height);
  const double grid = config_.build_grid_cm > 0.0f ? static_cast<double>(config_.build_grid_cm) : 1.0;
  const double cx = std::round(static_cast<double>(x) / grid) * grid;
  const double cy = std::round(static_cast<double>(y) / grid) * grid;

  // 거리: 서버가 아는 내 위치에서 격자에 맞춘 중심까지(경계 포함)
  const double range = static_cast<double>(config_.build_range_cm);
  const double dx = static_cast<double>(body->x) - cx;
  const double dy = static_cast<double>(body->y) - cy;
  if (dx * dx + dy * dy > range * range) {
    outcome.status = BuildStatus::kTooFar;
    return outcome;
  }

  // 겹침: 맵 밖, 구조물, 고갈되지 않은 노드, 방 안의 모든 플레이어(몸 위에 지으면 갇힌다)
  const Rect footprint{cx, cy, static_cast<double>(width) * 0.5, static_cast<double>(height) * 0.5};
  // 건설할 수 없는 맵(숲, 채석장)은 "구역 밖"과 같은 자리에서 거부한다(docs/content-maps.md 5.3).
  if (!map.def.buildable) {
    outcome.status = BuildStatus::kOutOfZone;
    return outcome;
  }
  // 건설 구역: 발자국 전체가 맵 중앙의 구역 안에 있어야 한다(경계에 닿는 것은 허용). 0이면 제한 없음(기본 구성의 농장 맵).
  if (map.def.build_zone_half_size_cm > 0.0f) {
    const double zone = static_cast<double>(map.def.build_zone_half_size_cm);
    const double zone_x = static_cast<double>(map.def.width) * 0.5;
    const double zone_y = static_cast<double>(map.def.height) * 0.5;
    if (footprint.cx - footprint.hw < zone_x - zone || footprint.cx + footprint.hw > zone_x + zone ||
        footprint.cy - footprint.hh < zone_y - zone || footprint.cy + footprint.hh > zone_y + zone) {
      outcome.status = BuildStatus::kOutOfZone;
      return outcome;
    }
  }
  bool blocked = footprint.cx - footprint.hw < 0.0 || footprint.cy - footprint.hh < 0.0 ||
                 footprint.cx + footprint.hw > static_cast<double>(map.def.width) ||
                 footprint.cy + footprint.hh > static_cast<double>(map.def.height);
  for (const Structure& other : farm_structures.structures()) {
    blocked = blocked || RectsOverlap(footprint, other.Footprint());
  }
  for (const Landmark& landmark : map.landmarks) {
    blocked = blocked || RectsOverlap(footprint, landmark.Footprint());  // 시작 집 위에는 지을 수 없다
  }
  // 출입구 앞(출입구 폭 x 가장자리에서 exit_front_clear_cm)에는 지을 수 없다. 닿기만 하는 것은 허용한다.
  for (const MapExit& exit : map.def.exits) {
    blocked = blocked || RectsOverlap(footprint, ExitFront(map.def, exit, config_.exit_front_clear_cm));
  }
  for (const ResourceNode& node : map.resources.nodes()) {
    blocked = blocked || (node.hp > 0 && CircleOverlapsRect(node.x, node.y, config_.node_collision_radius_cm, footprint));
  }
  // 이 맵에 있는 모든 플레이어(몸 위에 지으면 갇힌다). 다른 맵의 사람은 이 맵에 몸이 없다.
  for (const PlayerBody& player : map.world.players()) {
    blocked = blocked || CircleOverlapsRect(player.x, player.y, config_.player_radius_cm, footprint);
  }
  if (blocked) {
    outcome.status = BuildStatus::kBlocked;
    return outcome;
  }

  // 비용
  if (member.wood < config_.house_cost_wood || member.stone < config_.house_cost_stone) {
    outcome.status = BuildStatus::kNotEnoughResources;
    return outcome;
  }

  member.wood -= config_.house_cost_wood;
  member.stone -= config_.house_cost_stone;
  outcome.structure_id = farm_structures.Add(type, static_cast<float>(cx), static_cast<float>(cy));
  outcome.status = BuildStatus::kOk;
  outcome.wood = member.wood;
  outcome.stone = member.stone;
  return outcome;
}

// ---------------------------------------------------------------- 방 틱과 맵 (docs/content-maps.md)

void Room::Step(float dt_seconds) {
  // 1) 이동 계산: 모든 맵(사람이 없는 맵도 틱을 센다. 그래서 모든 맵의 World::tick()이 방 틱과 같다)
  for (const auto& map : maps_) {
    map->world.Step(dt_seconds);
  }
  ++tick_;
  // 2) 맵 이동 판정
  CrossExits();
}

void Room::CrossExits() {
  const double cross = static_cast<double>(config_.exit_cross_distance_cm);
  // 사람 번호 순서(members_는 들어온 순서 = player_id 순서). 한 사람은 이 반복에서 한 번만 보므로 한 틱에 많아야 한 번 넘어간다.
  for (Member& member : members_) {
    if (member.sleeping) {
      continue;  // 잠든 사람은 넘어가지 않는다(움직이지도 않지만, 자리에 그대로 잠든 경우도 막는다)
    }
    MapRuntime& from = *maps_[member.map_id];
    const PlayerBody* body = from.world.Find(member.player_id);
    if (body == nullptr) {
      continue;
    }
    const MapExit* exit = FindCrossingExit(from.def, body->x, body->y, cross);
    if (exit == nullptr || !HasMap(exit->to_map_id)) {
      continue;
    }
    const MapRuntime& to = *maps_[exit->to_map_id];
    const MapExit* back = FindExitTo(to.def, member.map_id);
    if (back == nullptr) {
      continue;  // 돌아오는 출입구가 없는 맵(설정 오류)으로는 넘어가지 않는다
    }
    float x = 0.0f;
    float y = 0.0f;
    ArrivalPoint(to.def, *back, AlongEdge(exit->edge, body->x, body->y), config_.exit_arrival_distance_cm, x, y);
    // 도착 자리가 막혀 있으면 가장 가까운 빈 자리. 단 넘어가는 구역 안은 고르지 않는다(도착하자마자 되돌아가지 않게).
    const MapDef& to_def = to.def;
    const World::SpotFilter outside_crossing = [&to_def, cross](float px, float py) {
      return FindCrossingExit(to_def, px, py, cross) == nullptr;
    };
    MoveBody(member, exit->to_map_id, x, y, outside_crossing, true);
  }
}

void Room::MoveBody(Member& member, std::uint32_t to_map, float x, float y, const World::SpotFilter& filter,
                    bool through_exit) {
  if (member.map_id == to_map) {
    maps_[to_map]->world.PlacePlayer(member.player_id, x, y, filter);
    return;
  }
  PlayerBody body;
  if (!maps_[member.map_id]->world.ExtractPlayer(member.player_id, body)) {
    return;  // 일어나지 않아야 하는 불일치
  }
  body.x = x;  // 방향(dir), 입력 번호(last_input_seq, has_input)는 그대로
  body.y = y;
  maps_[to_map]->world.InsertPlayer(body, filter);
  map_changes_.push_back(MapChange{member.player_id, member.map_id, to_map, through_exit});
  member.map_id = to_map;
}

std::vector<MapChange> Room::TakeMapChanges() {
  std::vector<MapChange> out;
  out.swap(map_changes_);
  return out;
}

const ResourceNode* Room::FindNode(std::uint32_t node_id, std::uint32_t* map_id) const {
  for (std::uint32_t i = 0; i < maps_.size(); ++i) {
    if (const ResourceNode* node = maps_[i]->resources.Find(node_id)) {
      if (map_id != nullptr) *map_id = i;
      return node;
    }
  }
  return nullptr;
}

bool Room::PlaceMember(std::uint64_t client_id, std::uint32_t map_id, float x, float y) {
  Member* member = FindMutableByClient(client_id);
  if (member == nullptr || !HasMap(map_id) || !std::isfinite(x) || !std::isfinite(y)) {
    return false;
  }
  MoveBody(*member, map_id, x, y, nullptr, false);
  return true;
}

}  // namespace game::play
