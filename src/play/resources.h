#pragma once

// ResourceField: 맵 하나의 자원 노드(나무, 돌)의 배치와 체력, 고갈과 재생(맵이 여러 개면 방이 맵마다 하나씩 가진다.
// 노드 번호는 방 안에서 맵을 넘어 이어진다: NodeLayout::first_id). 소켓과 시계를 모르는 순수 계산이며
// 시간은 호출하는 쪽이 넘기는 틱 번호로만 안다(그래서 시험이 결정적이다). docs/stage4-gather.md.
//
// 고갈된 노드는 밤 정산(RespawnAllDepleted)에 되살아난다. 낮 동안에는 밤에 자리를 못 찾은 노드만 재시도(Advance)한다
// (docs/content-day.md 5.4).
//
// 노드의 종류와 처음 위치는 방이 만들어질 때 고정 시드로 생성된다. 재생할 때는 위치가 새로 정해질 수 있다
// (구조물, 플레이어를 피해서). 체력이 바뀌거나 위치가 바뀐 노드는 "바뀜" 목록에 모아 두었다가 TakeChanges로 꺼내 간다.

#include <cstdint>
#include <vector>

#include "play/geometry.h"
#include "play/maps.h"
#include "play/play_config.h"

namespace game::play {

enum class ResourceKind : std::uint32_t {
  kTree = 0,  // 목재
  kRock = 1,  // 석재
};

// 재생할 자리를 고를 때 피해야 할 것들(방이 채운다). 구조물 발자국과 플레이어 몸(반지름에 노드 반지름을 이미 더했다).
struct SpotBlockers {
  struct Circle {
    double x = 0.0;
    double y = 0.0;
    double r = 0.0;  // 노드 중심이 이 원 안에 들면 막힌다
  };
  std::vector<Rect> rects;
  std::vector<Circle> circles;
};

// 맵 하나의 노드 배치 규칙(docs/content-maps.md 5.1, 5.3). 처음 배치와 재생이 같은 규칙을 쓴다.
struct NodeLayout {
  float width = 0.0f;  // 맵 크기
  float height = 0.0f;
  std::uint32_t tree_count = 0;
  std::uint32_t rock_count = 0;
  std::uint64_t seed = 0;            // 배치 시드(맵마다 다르다)
  std::uint32_t first_id = 1;        // 이 맵의 첫 노드 번호. 노드 번호는 방 안에서 맵을 넘어 이어진다
  float build_zone_half_size = 0.0f; // 건설 구역(노드 충돌 반지름만큼 넓힌 것) 안에는 두지 않는다. 0이면 제한 없음
  float center_clear_radius = 0.0f;  // 맵 중앙의 이 반지름 안에는 두지 않는다. 0이면 제한 없음
  std::vector<Rect> keep_out_rects;  // 노드 원이 겹치면 안 되는 곳(시작 집, 출입구 앞)
  struct Segment {
    double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
    double r = 0.0;  // 노드 중심이 선분에서 이 거리 안(r 미만)이면 막힌다
  };
  std::vector<Segment> keep_out_segments;  // 도착 자리(출입구 폭 전체의 도착 선분) 둘레
};

struct ResourceNode {
  std::uint32_t id = 0;  // 1부터. 방 안에서 유일
  ResourceKind kind = ResourceKind::kTree;
  float x = 0.0f;  // cm
  float y = 0.0f;  // cm
  std::uint32_t hp = 0;
  std::uint32_t max_hp = 0;
  // hp가 0이고 밤 정산에서 재생 자리를 못 찾았을 때, 이 틱이 되면 다시 찾는다. 재시도 예약이 없으면 kNoRetry.
  std::uint64_t respawn_tick = 0;
};

// 노드를 칠 수 있는가에 대한 판정(쿨다운은 플레이어 쪽 상태라 Room이 따로 본다).
enum class NodeCheck {
  kOk,
  kNotFound,
  kDepleted,
  kTooFar,
};

class ResourceField {
 public:
  static constexpr std::uint64_t kNoRetry = ~std::uint64_t{0};

  // 맵 하나(kSingle)의 배치: 설정의 나무/돌 수, 건설 구역, 시작 집, 시작 영역을 그대로 쓴다(map_layout과 상관없이).
  explicit ResourceField(const PlayConfig& config);
  // 맵 하나의 배치 규칙으로 만든다(Room이 맵마다 쓴다).
  ResourceField(const PlayConfig& config, NodeLayout layout);

  const std::vector<ResourceNode>& nodes() const { return nodes_; }
  // 이 맵의 노드. 다른 맵의 번호(이 맵의 번호 범위 밖)면 nullptr.
  const ResourceNode* Find(std::uint32_t node_id) const;
  const NodeLayout& layout() const { return layout_; }
  // 노드 원(중심 (x, y), 노드 충돌 반지름)이 배치 규칙의 고정 금지 구역(시작 집, 출입구 앞, 도착 둘레)에 걸리는가.
  bool InKeepOut(float x, float y) const;

  // 위치 (x, y)의 플레이어가 지금 이 노드를 칠 수 있는가. 상태를 바꾸지 않는다.
  // 확인 순서: 노드 없음 -> 고갈 -> 너무 멂. 거리는 중심 사이 거리이며 허용 거리와 같으면 허용한다.
  NodeCheck Check(std::uint32_t node_id, float x, float y) const;

  // 노드를 한 번 친다. Check가 kOk일 때만 부른다. 체력이 1 줄고(0 아래로 내려가지 않는다), 0이 되면 고갈 상태로
  // 다음 밤 정산까지 남는다(재생 시각을 예약하지 않는다). 바뀐 노드로 기록한다. 친 노드의 종류를 돌려준다.
  ResourceKind Hit(std::uint32_t node_id);

  // 밤 정산: 고갈된 노드를 모두 되살린다(체력 가득, 바뀐 노드로 기록). 되살린 노드 수를 돌려준다.
  // 재생 자리는 맵 안에서 blockers를 피하고 다른 노드와 떨어진 곳을 결정적 난수로 고른다(같은 설정, 같은 틱이면 같은 자리).
  // 자리를 못 찾은 노드는 고갈 상태로 두고 tick + respawn_retry_ticks에 Advance가 다시 찾도록 예약한다.
  std::uint32_t RespawnAllDepleted(std::uint64_t tick, const SpotBlockers& blockers);
  std::uint32_t RespawnAllDepleted(std::uint64_t tick) { return RespawnAllDepleted(tick, SpotBlockers{}); }

  // 낮 동안의 재시도: 밤 정산에서 자리를 못 찾아 재시도가 예약된 노드 중 예약 시각이 된 것만 다시 찾는다. 찾으면 되살리고,
  // 못 찾으면 respawn_retry_ticks 뒤로 다시 예약한다. 되살린 노드 수를 돌려준다. 그냥 고갈된 노드(채집으로 고갈)는 건드리지
  // 않는다.
  std::uint32_t Advance(std::uint64_t tick, const SpotBlockers& blockers);
  std::uint32_t Advance(std::uint64_t tick) { return Advance(tick, SpotBlockers{}); }

  std::uint32_t depleted_count() const { return depleted_count_; }

  struct Change {
    std::uint32_t node_id;
    std::uint32_t hp;
    float x;  // 재생으로 자리가 바뀌었을 수 있으니 위치도 함께 보낸다
    float y;
  };
  // 마지막 호출 이후 체력이 바뀐 노드를 (노드 번호 순으로, 번호당 한 번, 마지막 값으로) 꺼내고 비운다.
  std::vector<Change> TakeChanges();

  bool HasChanges() const { return !changed_ids_.empty(); }

  // 맵 정의에서 배치 규칙을 만든다: 나무/돌 수, 시드, 구역, 시작 영역, 시작 집, 출입구 앞(exit_front_clear_cm),
  // 도착 둘레(arrival_clear_radius_cm). first_id는 이 맵의 첫 노드 번호.
  static NodeLayout MakeLayout(const PlayConfig& config, const MapDef& map, std::uint32_t first_id);

 private:
  void MarkChanged(std::uint32_t node_id);
  ResourceNode* FindMutable(std::uint32_t node_id);
  // 노드 node_id를 놓을 자리를 찾는다. 성공하면 x, y에 넣는다.
  bool FindRespawnSpot(std::uint32_t node_id, std::uint64_t tick, const SpotBlockers& blockers, float& x, float& y) const;

  const PlayConfig config_;
  const NodeLayout layout_;
  std::vector<ResourceNode> nodes_;  // 번호 순서. nodes_[i].id == layout_.first_id + i
  std::vector<std::uint32_t> changed_ids_;
  // 자리 하나를 찾아 노드를 되살린다. 못 찾으면 재시도를 예약하고 false.
  bool TryRespawn(ResourceNode& node, std::uint64_t tick, const SpotBlockers& blockers);

  std::uint32_t depleted_count_ = 0;  // 고갈된 노드 수(0이면 RespawnAllDepleted가 훑지 않는다)
  std::uint32_t retry_count_ = 0;     // 재시도가 예약된 노드 수(0이면 Advance가 훑지 않는다)
};

}  // namespace game::play
