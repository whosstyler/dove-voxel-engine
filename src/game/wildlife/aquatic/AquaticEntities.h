#pragma once
#include "game/Entity.h"
#include "game/wildlife/aquatic/AquaticCommon.h"

// ---------------------------------------------------------------------------------------------
// Entity-based water life: dolphins, whales, sea turtles, jellyfish, crabs and koi. (Fish schools are not
// entities: FishSchools simulates them as groups.) Each factory adds the creature to ctx.entities.
// ---------------------------------------------------------------------------------------------
enum class AquaType : uint8_t
{
    Dolphin,
    Whale,
    Turtle,
    Jellyfish,
    Crab,
    Koi,
    Count
};

// Base of the aquatic entities: cozy - hits only startle them (they never lose health).
class AquaEntity : public Entity
{
public:
    AquaType aqua = AquaType::Koi;
    float startle = 0.0f; // seconds of panic left (swim faster, dive, hide)
    int fedCount = 0;     // snacks eaten (3 = befriended)
    void OnHit(GameContext& ctx, const DamageInfo& dmg) override;
};

// "food.fish_snack" (registered by the aquatic system if no one else did).
ItemId AquaSnackId();
// True when the selected hotbar stack is the fish snack.
bool AquaHoldingSnack(const GameContext& ctx);
// Feeds `e` the snack in hand: consumes one, hearts, sound, AnimalFed (and AnimalBefriended on the third).
bool AquaFeed(GameContext& ctx, AquaEntity& e);

// pos = water surface point of the pod's centre; the pod is placed just under the surface.
void SpawnDolphinPod(GameContext& ctx, const Vec3& pos, float surfaceY, int count, aqua::Rng& rng);
void SpawnWhale(GameContext& ctx, const Vec3& pos, float surfaceY, aqua::Rng& rng);
void SpawnTurtle(GameContext& ctx, const Vec3& pos, float surfaceY, aqua::Rng& rng);
// pos = a water cell centre (the jellyfish drifts around the column).
void SpawnJellyfish(GameContext& ctx, const Vec3& pos, aqua::Rng& rng);
// pos = feet on top of a sand block.
void SpawnCrab(GameContext& ctx, const Vec3& pos, aqua::Rng& rng);
void SpawnKoi(GameContext& ctx, const Vec3& pos, const Vec3& home, aqua::Rng& rng);

AquaEntity* AsAqua(Entity& e);
