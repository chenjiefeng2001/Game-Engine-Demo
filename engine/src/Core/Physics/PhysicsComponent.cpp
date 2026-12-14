#include "Engine/Core/Physics/PhysicsComponent.h"
#include "Engine/Core/Scene/Serializer.h"
#include <nlohmann/json.hpp>

// ── 注册到 JsonSerializer 反序列化工厂（文件作用域，静态初始化） ──
namespace {
    bool registerPhysics = []() -> bool {
        Engine::JsonSerializer::RegisterComponentType<Engine::PhysicsComponent>("PhysicsComponent");
        return true;
    }();
}

namespace Engine {

    PhysicsComponent::~PhysicsComponent() {
        DestroyBody();
    }

    void PhysicsComponent::StoreBodyDef(const BodyDef& def) {
        // Copy vertex arrays into locals first: def may be our own
        // stored def (self-copy during Deserialize+rebuild), whose
        // pointers alias the member vectors cleared below.
        std::vector<Vec2> chain;
        std::vector<Vec2> polygon;
        if (def.shape.chainVertices && def.shape.chainVertexCount > 0)
            chain.assign(def.shape.chainVertices,
                         def.shape.chainVertices +
                             def.shape.chainVertexCount);
        if (def.shape.polygonVertices && def.shape.polygonVertexCount > 0)
            polygon.assign(def.shape.polygonVertices,
                           def.shape.polygonVertices +
                               def.shape.polygonVertexCount);
        m_BodyDef = def;
        m_ChainVertices = std::move(chain);
        m_PolygonVertices = std::move(polygon);
        m_BodyDef.shape.chainVertices =
            m_ChainVertices.empty() ? nullptr : m_ChainVertices.data();
        m_BodyDef.shape.chainVertexCount =
            static_cast<int32_t>(m_ChainVertices.size());
        m_BodyDef.shape.polygonVertices =
            m_PolygonVertices.empty() ? nullptr : m_PolygonVertices.data();
        m_BodyDef.shape.polygonVertexCount =
            static_cast<int32_t>(m_PolygonVertices.size());
        m_HasBodyDef = true;
    }

    void PhysicsComponent::CreateBody(std::shared_ptr<IPhysicsWorld> world,
                                       const BodyDef& def) {
        // 如果已有 body，先销毁
        if (m_Body) {
            DestroyBody();
        }

        StoreBodyDef(def);
        m_World = std::move(world);
        m_Body = m_World->CreateBody(m_BodyDef);

        // 设置组件引用，用于碰撞事件路由
        if (m_Body) {
            m_Body->SetComponentRef(this);
        }
    }

    void PhysicsComponent::DestroyBody() {
        // 使用 shared_ptr 持有世界引用，确保调用 DestroyBody 时世界仍存活。
        // 如果世界已被其他途径释放，则 m_World 为空，只释放 body 引用。
        if (m_Body && m_World) {
            m_World->DestroyBody(m_Body.get());
        }
        m_Body.reset();
        m_World.reset();
    }

    void PhysicsComponent::SyncTransformToPhysics(const Vec2& position, float32 angle) {
        if (m_Body) {
            m_Body->SetTransform(position, angle);
        }
    }

    void PhysicsComponent::SyncPhysicsToTransform(Vec2& outPosition, float32& outAngle) const {
        if (m_Body) {
            outPosition = m_Body->GetPosition();
            outAngle    = m_Body->GetAngle();
        } else {
            outPosition = Vec2(0.0f, 0.0f);
            outAngle    = 0.0f;
        }
    }

    // ============================================================
    // Serialize / Deserialize — JSON
    // ============================================================

    void PhysicsComponent::Serialize(nlohmann::json& json) const {
        json["type"] = "PhysicsComponent";
        auto& data = json["data"];
        data["hasBody"] = (m_Body != nullptr);
        if (!m_HasBodyDef)
            return;
        const BodyDef& d = m_BodyDef;
        nlohmann::json def;
        def["type"] = static_cast<int>(d.type);
        def["position"] = {d.position.x, d.position.y};
        def["angle"] = d.angle;
        def["linearVelocity"] = {d.linearVelocity.x, d.linearVelocity.y};
        def["angularVelocity"] = d.angularVelocity;
        nlohmann::json shape;
        shape["type"] = static_cast<int>(d.shape.type);
        shape["boxSize"] = {d.shape.boxSize.x, d.shape.boxSize.y};
        shape["circleRadius"] = d.shape.circleRadius;
        shape["edgeStart"] = {d.shape.edgeStart.x, d.shape.edgeStart.y};
        shape["edgeEnd"] = {d.shape.edgeEnd.x, d.shape.edgeEnd.y};
        shape["offset"] = {d.shape.offset.x, d.shape.offset.y};
        shape["isSensor"] = d.shape.isSensor;
        const auto points = [](const Vec2* p, int32_t n) {
            nlohmann::json arr = nlohmann::json::array();
            for (int32_t i = 0; i < n; ++i)
                arr.push_back({p[i].x, p[i].y});
            return arr;
        };
        if (d.shape.chainVertexCount > 0 && d.shape.chainVertices)
            shape["chain"] = points(d.shape.chainVertices,
                                    d.shape.chainVertexCount);
        if (d.shape.polygonVertexCount > 0 && d.shape.polygonVertices)
            shape["polygon"] = points(d.shape.polygonVertices,
                                      d.shape.polygonVertexCount);
        def["shape"] = shape;
        def["material"] = {{"friction", d.material.friction},
                           {"restitution", d.material.restitution},
                           {"density", d.material.density}};
        def["linearDamping"] = d.linearDamping;
        def["angularDamping"] = d.angularDamping;
        def["fixedRotation"] = d.fixedRotation;
        def["allowSleep"] = d.allowSleep;
        def["categoryBits"] = d.categoryBits;
        def["maskBits"] = d.maskBits;
        def["groupIndex"] = d.groupIndex;
        def["isBullet"] = d.isBullet;
        data["bodyDef"] = def;
    }

    bool PhysicsComponent::Deserialize(const nlohmann::json& json) {
        if (!json.contains("data")) return true;
        const auto& data = json["data"];
        if (!data.contains("bodyDef") || !data["bodyDef"].is_object()) {
            // Legacy format (hasBody flag only): nothing to rebuild.
            m_HasBodyDef = false;
            return true;
        }
        const auto& def = data["bodyDef"];
        BodyDef parsed;
        std::vector<Vec2> chain;
        std::vector<Vec2> polygon;
        const auto readVec2 = [](const nlohmann::json& v, Vec2& out) {
            if (v.is_array() && v.size() >= 2 && v[0].is_number() &&
                v[1].is_number())
                out = Vec2(v[0].get<float32>(), v[1].get<float32>());
        };
        const auto readPoints = [](const nlohmann::json& v,
                                   std::vector<Vec2>& out) {
            out.clear();
            if (!v.is_array() || v.size() > 4096)
                return;
            for (const auto& p : v) {
                if (p.is_array() && p.size() >= 2 && p[0].is_number() &&
                    p[1].is_number())
                    out.push_back(
                        Vec2(p[0].get<float32>(), p[1].get<float32>()));
            }
        };
        const auto readInt = [](const nlohmann::json& obj, const char* key,
                                int& out) {
            if (obj.contains(key) && obj[key].is_number())
                out = obj[key].get<int>();
        };
        const auto readFloat = [](const nlohmann::json& obj, const char* key,
                                  float32& out) {
            if (obj.contains(key) && obj[key].is_number())
                out = obj[key].get<float32>();
        };
        const auto readBool = [](const nlohmann::json& obj, const char* key,
                                 bool& out) {
            if (obj.contains(key) && obj[key].is_boolean())
                out = obj[key].get<bool>();
        };
        int typeInt = static_cast<int>(parsed.type);
        readInt(def, "type", typeInt);
        if (typeInt >= 0 && typeInt <= 2)
            parsed.type = static_cast<BodyType>(typeInt);
        if (def.contains("position"))
            readVec2(def["position"], parsed.position);
        readFloat(def, "angle", parsed.angle);
        if (def.contains("linearVelocity"))
            readVec2(def["linearVelocity"], parsed.linearVelocity);
        readFloat(def, "angularVelocity", parsed.angularVelocity);
        if (def.contains("shape") && def["shape"].is_object()) {
            const auto& shape = def["shape"];
            int shapeInt = static_cast<int>(parsed.shape.type);
            readInt(shape, "type", shapeInt);
            if (shapeInt >= 0 && shapeInt <= 4)
                parsed.shape.type = static_cast<ShapeType>(shapeInt);
            if (shape.contains("boxSize"))
                readVec2(shape["boxSize"], parsed.shape.boxSize);
            readFloat(shape, "circleRadius", parsed.shape.circleRadius);
            if (shape.contains("edgeStart"))
                readVec2(shape["edgeStart"], parsed.shape.edgeStart);
            if (shape.contains("edgeEnd"))
                readVec2(shape["edgeEnd"], parsed.shape.edgeEnd);
            if (shape.contains("offset"))
                readVec2(shape["offset"], parsed.shape.offset);
            readBool(shape, "isSensor", parsed.shape.isSensor);
            if (shape.contains("chain"))
                readPoints(shape["chain"], chain);
            if (shape.contains("polygon"))
                readPoints(shape["polygon"], polygon);
        }
        if (def.contains("material") && def["material"].is_object()) {
            const auto& mat = def["material"];
            readFloat(mat, "friction", parsed.material.friction);
            readFloat(mat, "restitution", parsed.material.restitution);
            readFloat(mat, "density", parsed.material.density);
        }
        readFloat(def, "linearDamping", parsed.linearDamping);
        readFloat(def, "angularDamping", parsed.angularDamping);
        readBool(def, "fixedRotation", parsed.fixedRotation);
        readBool(def, "allowSleep", parsed.allowSleep);
        int categoryInt = parsed.categoryBits;
        readInt(def, "categoryBits", categoryInt);
        parsed.categoryBits = static_cast<uint16>(
            std::max(0, std::min(categoryInt, 0xFFFF)));
        int maskInt = parsed.maskBits;
        readInt(def, "maskBits", maskInt);
        parsed.maskBits =
            static_cast<uint16>(std::max(0, std::min(maskInt, 0xFFFF)));
        readInt(def, "groupIndex", parsed.groupIndex);
        readBool(def, "isBullet", parsed.isBullet);

        parsed.shape.chainVertices =
            chain.empty() ? nullptr : chain.data();
        parsed.shape.chainVertexCount =
            static_cast<int32_t>(chain.size());
        parsed.shape.polygonVertices =
            polygon.empty() ? nullptr : polygon.data();
        parsed.shape.polygonVertexCount =
            static_cast<int32_t>(polygon.size());
        StoreBodyDef(parsed);

        // Rebuild immediately when a world is already bound; without
        // one the stored def stays pending for an external
        // CreateBody(world, GetStoredBodyDef()) by the scene loader.
        if (m_World)
            CreateBody(m_World, m_BodyDef);
        return true;
    }

} // namespace Engine
