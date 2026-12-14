// ShaderGraph JSON serialization: ToJSON/FromJSON were placeholders
// ("{}" / false), so graphs could neither persist nor feed the undo
// snapshot system. Round-trip must preserve node types, pin default
// values, links (via pin-order remapping), blackboard properties and
// the master node; unknown types and malformed input reject cleanly
// without touching the live graph.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "Engine/Editor/ShaderGraph/ShaderNodes.h"

using namespace Engine::ShaderGraph;

namespace {

ShaderGraph BuildSampleGraph() {
    ShaderGraph g;
    const uint32 masterId =
        g.AddNode(std::make_unique<PBRMasterNode>(0));
    g.SetMasterNodeId(masterId);
    const uint32 addId = g.AddNode(std::make_unique<AddNode>(0));
    auto floatNode = std::make_unique<FloatNode>(0);
    floatNode->SetValue(2.5f);
    const uint32 floatId = g.AddNode(std::move(floatNode));
    auto colorNode = std::make_unique<ColorNode>(0);
    colorNode->SetColor(glm::vec4(0.25f, 0.5f, 0.75f, 1.0f));
    const uint32 colorId = g.AddNode(std::move(colorNode));
    const uint32 propId = g.AddNode(
        std::make_unique<PropertyNode>(0, "Speed", PinType::Float));

    const uint32 floatOut = g.GetNode(floatId)->GetOutputPins()[0].id;
    const uint32 addInA = g.GetNode(addId)->GetInputPins()[0].id;
    const uint32 colorOut = g.GetNode(colorId)->GetOutputPins()[0].id;
    const uint32 addInB = g.GetNode(addId)->GetInputPins()[1].id;
    g.AddLink(floatId, floatOut, addId, addInA);
    g.AddLink(colorId, colorOut, addId, addInB);
    g.GetNode(addId)->SetPosition(120.0f, 240.0f);
    g.GetNode(propId)->SetCollapsed(true);

    ShaderGraph::BlackboardProperty prop;
    prop.name = "Speed";
    prop.type = PinType::Float;
    prop.value.f[0] = 3.5f;
    prop.tooltip = "tip";
    g.AddProperty(prop);
    return g;
}

template <typename T>
T* FindNodeOfType(ShaderGraph& g) {
    for (auto& [id, node] : g.GetNodes())
        if (auto* hit = dynamic_cast<T*>(node.get()))
            return hit;
    return nullptr;
}

} // namespace

TEST(ShaderGraphSerialize, RoundTripPreservesNodesLinksProperties) {
    ShaderGraph g = BuildSampleGraph();
    ASSERT_EQ(g.GetNodes().size(), 5u);
    ASSERT_EQ(g.GetLinks().size(), 2u);
    const uint32 masterId = g.GetMasterNodeId();
    ASSERT_NE(masterId, 0u);

    const std::string json = g.ToJSON();
    const auto parsed = nlohmann::json::parse(json);
    EXPECT_EQ(parsed["version"].get<int>(), 1);
    EXPECT_EQ(parsed["nodes"].size(), 5u);
    EXPECT_EQ(parsed["links"].size(), 2u);
    EXPECT_EQ(parsed["properties"].size(), 1u);

    ShaderGraph h;
    ASSERT_TRUE(h.FromJSON(json));
    EXPECT_EQ(h.GetNodes().size(), 5u);
    EXPECT_EQ(h.GetLinks().size(), 2u);
    EXPECT_EQ(h.GetProperties().size(), 1u);
    EXPECT_EQ(h.GetMasterNodeId(), masterId);
    EXPECT_NE(h.GetNode(masterId), nullptr);

    auto* floatNode = FindNodeOfType<FloatNode>(h);
    ASSERT_NE(floatNode, nullptr);
    EXPECT_FLOAT_EQ(floatNode->GetValue(), 2.5f);

    auto* colorNode = FindNodeOfType<ColorNode>(h);
    ASSERT_NE(colorNode, nullptr);
    EXPECT_FLOAT_EQ(colorNode->GetColor().g, 0.5f);
    EXPECT_FLOAT_EQ(colorNode->GetColor().b, 0.75f);

    auto* addNode = FindNodeOfType<AddNode>(h);
    ASSERT_NE(addNode, nullptr);
    EXPECT_FLOAT_EQ(addNode->GetPosX(), 120.0f);
    EXPECT_FLOAT_EQ(addNode->GetPosY(), 240.0f);
    // Both Add inputs were linked in the source graph.
    EXPECT_TRUE(addNode->GetInputPins()[0].isConnected);
    EXPECT_TRUE(addNode->GetInputPins()[1].isConnected);

    auto* propNode = FindNodeOfType<PropertyNode>(h);
    ASSERT_NE(propNode, nullptr);
    EXPECT_EQ(propNode->m_PropertyName, "Speed");
    EXPECT_TRUE(propNode->IsCollapsed());

    const auto& prop = h.GetProperties()[0];
    EXPECT_EQ(prop.name, "Speed");
    EXPECT_EQ(prop.type, PinType::Float);
    EXPECT_FLOAT_EQ(prop.value.f[0], 3.5f);
    EXPECT_EQ(prop.tooltip, "tip");
}

TEST(ShaderGraphSerialize, UnknownNodeTypeRejectsAndLeavesGraphUntouched) {
    ShaderGraph g = BuildSampleGraph();
    auto parsed = nlohmann::json::parse(g.ToJSON());
    parsed["nodes"][0]["type"] = "NoSuchNodeType946";
    EXPECT_FALSE(g.FromJSON(parsed.dump()));
    EXPECT_EQ(g.GetNodes().size(), 5u);
    EXPECT_EQ(g.GetLinks().size(), 2u);
}

TEST(ShaderGraphSerialize, MalformedJsonRejectedAndLeavesGraphUntouched) {
    ShaderGraph g = BuildSampleGraph();
    EXPECT_FALSE(g.FromJSON("{ this is not json ]"));
    EXPECT_FALSE(g.FromJSON("[1, 2, 3]"));
    EXPECT_EQ(g.GetNodes().size(), 5u);
}

TEST(ShaderGraphSerialize, SaveLoadFileRoundTrip) {
    ShaderGraph g = BuildSampleGraph();
    const std::string path =
        (std::filesystem::temp_directory_path() /
         "engine_shadergraph_roundtrip.json")
            .string();
    ASSERT_TRUE(g.SaveToFile(path));

    ShaderGraph h;
    ASSERT_TRUE(h.LoadFromFile(path));
    EXPECT_EQ(h.GetNodes().size(), 5u);
    EXPECT_EQ(h.GetLinks().size(), 2u);
    EXPECT_EQ(h.GetMasterNodeId(), g.GetMasterNodeId());

    EXPECT_FALSE(h.LoadFromFile(path + ".missing"));
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST(ShaderGraphSerialize, RenamedNodeKeepsNameThroughRoundTrip) {
    ShaderGraph g = BuildSampleGraph();
    auto* addNode = FindNodeOfType<AddNode>(g);
    ASSERT_NE(addNode, nullptr);
    addNode->SetName("MyAdder");

    ShaderGraph h;
    ASSERT_TRUE(h.FromJSON(g.ToJSON()));
    auto* restored = FindNodeOfType<AddNode>(h);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->GetName(), "MyAdder");
}

TEST(ShaderGraphSerialize, EmptyGraphRoundTrips) {
    ShaderGraph g;
    ShaderGraph h;
    ASSERT_TRUE(h.FromJSON(g.ToJSON()));
    EXPECT_EQ(h.GetNodes().size(), 0u);
    EXPECT_EQ(h.GetLinks().size(), 0u);
}
