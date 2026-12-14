// PhysicsComponent BodyDef serialization round-trip: the component
// previously persisted only a hasBody flag, so scene save/load lost
// every physics body definition. CreateBody now deep-stores the def
// (chain/polygon vertices included); Serialize writes it in full and
// Deserialize restores it — rebuilding immediately when a world is
// bound, staying pending (HasStoredBodyDef) otherwise.

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include "Engine/Core/Physics/Bare2DPhysicsWorld.h"
#include "Engine/Core/Physics/PhysicsComponent.h"

using namespace Engine;

namespace {

BodyDef RichBoxDef() {
    BodyDef def;
    def.type = BodyType::Dynamic;
    def.position = Vec2(1.0f, 2.0f);
    def.angle = 0.3f;
    def.linearVelocity = Vec2(0.5f, -1.0f);
    def.angularVelocity = 0.25f;
    def.shape.type = ShapeType::Box;
    def.shape.boxSize = Vec2(0.5f, 0.25f);
    def.shape.offset = Vec2(0.1f, -0.2f);
    def.shape.isSensor = false;
    def.material.friction = 0.7f;
    def.material.restitution = 0.1f;
    def.material.density = 2.5f;
    def.linearDamping = 0.05f;
    def.angularDamping = 0.1f;
    def.fixedRotation = true;
    def.allowSleep = false;
    def.categoryBits = 0x0004;
    def.maskBits = 0xFFFE;
    def.groupIndex = -2;
    def.isBullet = true;
    return def;
}

} // namespace

TEST(PhysicsComponentSerialize, FullBodyDefRoundTripsWithoutWorld) {
    auto world =
        std::make_shared<Bare2DPhysicsWorld>(Vec2(0.0f, -9.8f));
    PhysicsComponent comp;
    comp.CreateBody(world, RichBoxDef());
    ASSERT_TRUE(comp.HasBody());
    ASSERT_TRUE(comp.HasStoredBodyDef());

    nlohmann::json json;
    comp.Serialize(json);
    ASSERT_TRUE(json["data"].contains("bodyDef"));
    const auto& def = json["data"]["bodyDef"];
    EXPECT_EQ(def["type"].get<int>(), 1);
    EXPECT_FLOAT_EQ(def["position"][0].get<float>(), 1.0f);
    EXPECT_FLOAT_EQ(def["position"][1].get<float>(), 2.0f);
    EXPECT_FLOAT_EQ(def["angle"].get<float>(), 0.3f);
    EXPECT_EQ(def["shape"]["type"].get<int>(), 0);
    EXPECT_FLOAT_EQ(def["shape"]["boxSize"][1].get<float>(), 0.25f);
    EXPECT_FLOAT_EQ(def["material"]["density"].get<float>(), 2.5f);
    EXPECT_EQ(def["categoryBits"].get<int>(), 0x0004);
    EXPECT_EQ(def["maskBits"].get<int>(), 0xFFFE);
    EXPECT_EQ(def["groupIndex"].get<int>(), -2);
    EXPECT_TRUE(def["isBullet"].get<bool>());
    EXPECT_FALSE(def["allowSleep"].get<bool>());

    // Fresh component without a world: def restores as pending and a
    // second Serialize reproduces the identical bodyDef subtree.
    PhysicsComponent restored;
    ASSERT_TRUE(restored.Deserialize(json));
    EXPECT_TRUE(restored.HasStoredBodyDef());
    EXPECT_FALSE(restored.HasBody());
    nlohmann::json json2;
    restored.Serialize(json2);
    EXPECT_EQ(json2["data"]["bodyDef"], def);
    EXPECT_FLOAT_EQ(restored.GetStoredBodyDef().material.friction, 0.7f);
    EXPECT_EQ(restored.GetStoredBodyDef().categoryBits, 0x0004);
}

TEST(PhysicsComponentSerialize, DeserializeRebuildsWhenWorldBound) {
    auto world =
        std::make_shared<Bare2DPhysicsWorld>(Vec2(0.0f, -9.8f));
    PhysicsComponent source;
    source.CreateBody(world, RichBoxDef());
    nlohmann::json json;
    source.Serialize(json);

    PhysicsComponent restored;
    BodyDef dummy;
    dummy.type = BodyType::Static;
    dummy.shape.type = ShapeType::Circle;
    dummy.shape.circleRadius = 3.0f;
    restored.CreateBody(world, dummy);
    ASSERT_TRUE(restored.HasBody());
    ASSERT_TRUE(restored.Deserialize(json));
    ASSERT_TRUE(restored.HasBody());
    const IPhysicsBody* body = restored.GetBody();
    ASSERT_NE(body, nullptr);
    EXPECT_EQ(body->GetType(), BodyType::Dynamic);
    EXPECT_FLOAT_EQ(body->GetLinearDamping(), 0.05f);
    EXPECT_FLOAT_EQ(body->GetAngularDamping(), 0.1f);
    EXPECT_FLOAT_EQ(body->GetPosition().x, 1.0f);
    EXPECT_FLOAT_EQ(body->GetPosition().y, 2.0f);
    EXPECT_FLOAT_EQ(body->GetAngle(), 0.3f);
}

TEST(PhysicsComponentSerialize, ChainVerticesRoundTrip) {
    nlohmann::json json;
    json["type"] = "PhysicsComponent";
    json["data"]["hasBody"] = true;
    json["data"]["bodyDef"] = {
        {"type", 0},
        {"shape",
         {{"type", 3},
          {"chain", {{-1.0, 0.0}, {0.5, 0.25}, {2.0, -0.5}}}}},
    };
    PhysicsComponent comp;
    ASSERT_TRUE(comp.Deserialize(json));
    ASSERT_TRUE(comp.HasStoredBodyDef());
    const BodyDef& def = comp.GetStoredBodyDef();
    EXPECT_EQ(def.type, BodyType::Static);
    EXPECT_EQ(def.shape.type, ShapeType::Chain);
    ASSERT_EQ(def.shape.chainVertexCount, 3);
    ASSERT_NE(def.shape.chainVertices, nullptr);
    EXPECT_FLOAT_EQ(def.shape.chainVertices[1].x, 0.5f);
    EXPECT_FLOAT_EQ(def.shape.chainVertices[1].y, 0.25f);
    EXPECT_FLOAT_EQ(def.shape.chainVertices[2].x, 2.0f);

    nlohmann::json out;
    comp.Serialize(out);
    EXPECT_EQ(out["data"]["bodyDef"]["shape"]["chain"],
              json["data"]["bodyDef"]["shape"]["chain"]);
}

TEST(PhysicsComponentSerialize, LegacyHasBodyOnlyJsonStillLoads) {
    nlohmann::json json;
    json["type"] = "PhysicsComponent";
    json["data"]["hasBody"] = true;
    PhysicsComponent comp;
    EXPECT_TRUE(comp.Deserialize(json));
    EXPECT_FALSE(comp.HasStoredBodyDef());
    EXPECT_FALSE(comp.HasBody());
}
