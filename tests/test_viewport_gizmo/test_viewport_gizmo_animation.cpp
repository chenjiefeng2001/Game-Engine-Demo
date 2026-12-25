#include "test_viewport_gizmo_common.h"

namespace {

TEST(EditorAnimationTimeline, ModelValidatesSortsAndRecalculatesDuration) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.name = "Walk";
    const uint32 trackId =
        A::AddEditorAnimationTrack(timeline, "RootX",
                                   Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    A::EditorAnimationKeyframe later;
    later.id = 10;
    later.time = 2.0f;
    later.value = {5.0f, 0, 0, 1};
    later.dimension = 1;
    A::EditorAnimationKeyframe earlier;
    earlier.id = 11;
    earlier.time = 0.5f;
    earlier.value = {1.0f, 0, 0, 1};
    earlier.dimension = 1;
    track->keyframes = {later, earlier};
    A::SortEditorAnimationTrackKeyframes(*track);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);
    A::EditorAnimationMarker marker;
    marker.id = 20;
    marker.time = 1.25f;
    marker.name = "Footstep";
    timeline.markers.push_back(marker);
    const float duration = A::RecalculateEditorAnimationDuration(timeline);
    EXPECT_FLOAT_EQ(duration, 2.0f);
    EXPECT_TRUE(A::ValidateEditorAnimationTimeline(timeline));
    // Duplicate ids fail closed.
    A::EditorAnimationMarker duplicate = marker;
    duplicate.id = 20;
    timeline.markers.push_back(duplicate);
    EXPECT_FALSE(A::ValidateEditorAnimationTimeline(timeline));
}

TEST(EditorAnimationTimelineState, KeyframeUndoRedoAndValidation) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("RootX", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    const uint32 keyId =
        state.AddKeyframe(trackId, 1.0f, {3.0f, 0, 0, 1});
    ASSERT_NE(keyId, 0u);
    EXPECT_EQ(state.Timeline().tracks[0].keyframes.size(), 1u);
    std::array<float, 4> values{7.0f, 0, 0, 1};
    EXPECT_TRUE(state.SetKeyframeValue(trackId, keyId, values));
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].value[0], 7.0f);
    EXPECT_TRUE(state.MoveKeyframe(trackId, keyId, 2.0f));
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].time, 2.0f);
    // Invalid edit is rejected and does not enter history.
    const size_t depthBefore = state.UndoDepth();
    EXPECT_FALSE(state.MoveKeyframe(trackId, keyId,
                                   std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(state.UndoDepth(), depthBefore);
    EXPECT_TRUE(state.Undo());
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].time, 1.0f);
    EXPECT_TRUE(state.Redo());
    EXPECT_FLOAT_EQ(state.Timeline().tracks[0].keyframes[0].time, 2.0f);
    EXPECT_TRUE(state.RemoveKeyframe(trackId, keyId));
    EXPECT_TRUE(state.Timeline().tracks[0].keyframes.empty());
    EXPECT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().tracks[0].keyframes.size(), 1u);
}

TEST(EditorAnimationTimelineState, KeyframeClipboardDuplicateAndUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    const uint32 vecTrack =
        state.AddTrack("V", Engine::AnimationPropertyType::Vec3);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(vecTrack, 0u);
    const uint32 keyId =
        state.AddKeyframe(trackId, 1.0f, {3.0f, 0, 0, 1});
    ASSERT_NE(keyId, 0u);
    EXPECT_FALSE(state.CopySelectedKeyframe());
    EXPECT_TRUE(state.SelectKeyframe(trackId, keyId));
    EXPECT_TRUE(state.CopySelectedKeyframe());
    EXPECT_TRUE(state.HasKeyframeClipboard());
    EXPECT_FALSE(state.PasteKeyframeAt(vecTrack, 0.0f));
    EXPECT_FALSE(state.PasteKeyframeAt(
        trackId, std::numeric_limits<float>::quiet_NaN()));
    EXPECT_TRUE(state.PasteKeyframeAt(trackId, 2.0f));
    const uint32 pastedId = state.GetSelection().keyframeId;
    EXPECT_NE(pastedId, 0u);
    const A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].value[0], 3.0f);

    ASSERT_TRUE(state.SetKeyframeValue(trackId, pastedId, {7.0f, 0, 0, 1}));
    ASSERT_TRUE(state.CopySelectedKeyframe());
    ASSERT_TRUE(state.PasteKeyframeAt(trackId, 2.0f));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[1].value[0], 7.0f);

    EXPECT_FALSE(state.DuplicateSelectedKeyframe(0.0f));
    ASSERT_TRUE(state.DuplicateSelectedKeyframe(0.5f));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_EQ(track->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(track->keyframes[2].time, 2.5f);
    EXPECT_FLOAT_EQ(track->keyframes[2].value[0], 7.0f);
    EXPECT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 2u);
    EXPECT_TRUE(state.Redo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 3u);
    EXPECT_TRUE(state.DeleteSelectedKeyframe());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 2u);
    EXPECT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 3u);
}

TEST(EditorAnimationTimelineState, TrackClipboardDuplicateAndDelete) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("Move", Engine::AnimationPropertyType::Vec3);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.0f, {1, 2, 3, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 1.0f, {4, 5, 6, 1}), 0u);
    EXPECT_FALSE(state.CopySelectedTrack());
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.CopySelectedTrack());
    EXPECT_TRUE(state.HasTrackClipboard());
    EXPECT_FALSE(state.PasteTrackAt(
        std::numeric_limits<float>::quiet_NaN()));
    ASSERT_TRUE(state.PasteTrackAt(0.25f));
    ASSERT_EQ(state.Timeline().tracks.size(), 2u);
    uint32 pastedTrackId = state.GetSelection().trackId;
    const A::EditorAnimationTrack* pasted =
        A::FindEditorAnimationTrack(state.Timeline(), pastedTrackId);
    ASSERT_NE(pasted, nullptr);
    EXPECT_EQ(pasted->name, "Move Copy");
    EXPECT_EQ(pasted->type, Engine::AnimationPropertyType::Vec3);
    ASSERT_EQ(pasted->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(pasted->keyframes[0].time, 0.25f);
    EXPECT_FLOAT_EQ(pasted->keyframes[1].time, 1.25f);
    EXPECT_FLOAT_EQ(pasted->keyframes[1].value[1], 5.0f);
    EXPECT_NE(pasted->id, trackId);

    ASSERT_TRUE(state.DuplicateSelectedTrack(0.5f));
    ASSERT_EQ(state.Timeline().tracks.size(), 3u);
    pastedTrackId = state.GetSelection().trackId;
    pasted = A::FindEditorAnimationTrack(state.Timeline(), pastedTrackId);
    ASSERT_NE(pasted, nullptr);
    ASSERT_EQ(pasted->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(pasted->keyframes[0].time, 0.75f);
    EXPECT_FLOAT_EQ(pasted->keyframes[1].time, 1.75f);
    EXPECT_EQ(pasted->name, "Move Copy 2");

    ASSERT_TRUE(state.DeleteSelectedTrack());
    EXPECT_EQ(state.Timeline().tracks.size(), 2u);
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().tracks.size(), 3u);
    ASSERT_TRUE(state.Redo());
    EXPECT_EQ(state.Timeline().tracks.size(), 2u);
}

TEST(EditorAnimationTimelineState, TrimSplitAndRangeEventCommands) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    for (uint32 i = 0; i < 4u; ++i)
        ASSERT_NE(state.AddKeyframe(trackId, static_cast<float>(i),
                                    {static_cast<float>(i), 0, 0, 1}),
                  0u);
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.TrimSelectedTrack(1.0f, 2.0f));
    const A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 4u);
    ASSERT_TRUE(state.Redo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_EQ(track->keyframes.size(), 2u);
    ASSERT_TRUE(state.Undo());
    EXPECT_FALSE(state.TrimSelectedTrack(0.0f, 3.0f));
    EXPECT_FALSE(state.TrimSelectedTrack(
        std::numeric_limits<float>::quiet_NaN(), 2.0f));

    A::EditorAnimationTimelineState splitState;
    const uint32 splitTrack =
        splitState.AddTrack("Walk", Engine::AnimationPropertyType::Float);
    for (uint32 i = 0; i < 4u; ++i)
        ASSERT_NE(splitState.AddKeyframe(splitTrack,
                                         static_cast<float>(i),
                                         {static_cast<float>(i), 0, 0, 1}),
                  0u);
    ASSERT_TRUE(splitState.SelectTrack(splitTrack));
    EXPECT_FALSE(splitState.SplitSelectedTrackAt(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(splitState.SplitSelectedTrackAt(10.0f));
    ASSERT_TRUE(splitState.SplitSelectedTrackAt(1.5f));
    ASSERT_EQ(splitState.Timeline().tracks.size(), 2u);
    const A::EditorAnimationTrack* left =
        A::FindEditorAnimationTrack(splitState.Timeline(), splitTrack);
    ASSERT_NE(left, nullptr);
    EXPECT_EQ(left->name, "Walk (Left)");
    ASSERT_EQ(left->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(left->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(left->keyframes[1].time, 1.0f);
    const uint32 rightId = splitState.GetSelection().trackId;
    const A::EditorAnimationTrack* right =
        A::FindEditorAnimationTrack(splitState.Timeline(), rightId);
    ASSERT_NE(right, nullptr);
    EXPECT_EQ(right->name, "Walk (Right)");
    ASSERT_EQ(right->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(right->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(right->keyframes[1].time, 1.5f);
    EXPECT_NE(right->keyframes[0].id, left->keyframes[0].id);
    ASSERT_TRUE(splitState.Undo());
    EXPECT_EQ(splitState.Timeline().tracks.size(), 1u);
    ASSERT_TRUE(splitState.Redo());
    EXPECT_EQ(splitState.Timeline().tracks.size(), 2u);

    const uint32 rangeId = state.AddRange(0.0f, 1.0f, "Intro");
    const uint32 eventId = state.AddEvent(0.5f, "Hit", "payload");
    ASSERT_NE(rangeId, 0u);
    ASSERT_NE(eventId, 0u);
    EXPECT_TRUE(state.RemoveRange(rangeId));
    EXPECT_FALSE(state.RemoveRange(rangeId));
    EXPECT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().ranges.size(), 1u);
    EXPECT_TRUE(state.RemoveEvent(eventId));
    EXPECT_FALSE(state.RemoveEvent(eventId));
    EXPECT_TRUE(state.Undo());
    EXPECT_EQ(state.Timeline().events.size(), 1u);
}

TEST(EditorAnimationTimelineState, RetimeReverseQuantizeReduceAndUndo) {
    namespace A = Engine::Animation;
    auto addTrack = [](A::EditorAnimationTimelineState& state) {
        const uint32 id =
            state.AddTrack("X", Engine::AnimationPropertyType::Float);
        state.SelectTrack(id);
        return id;
    };
    A::EditorAnimationTimelineState retime;
    const uint32 retimeTrack = addTrack(retime);
    for (float t : {0.0f, 1.0f, 2.0f})
        ASSERT_NE(retime.AddKeyframe(retimeTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(retime.RetimeSelectedTrack(0.0f, 0.0f));
    EXPECT_FALSE(retime.RetimeSelectedTrack(1.0f, 0.0f));
    EXPECT_FALSE(retime.RetimeSelectedTrack(
        2.0f, std::numeric_limits<float>::quiet_NaN()));
    ASSERT_TRUE(retime.RetimeSelectedTrack(2.0f, 0.5f));
    const A::EditorAnimationTrack* rt =
        A::FindEditorAnimationTrack(retime.Timeline(), retimeTrack);
    ASSERT_NE(rt, nullptr);
    ASSERT_EQ(rt->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(rt->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(rt->keyframes[1].time, 2.5f);
    EXPECT_FLOAT_EQ(rt->keyframes[2].time, 4.5f);
    ASSERT_TRUE(retime.Undo());
    rt = A::FindEditorAnimationTrack(retime.Timeline(), retimeTrack);
    EXPECT_FLOAT_EQ(rt->keyframes[0].time, 0.0f);
    ASSERT_TRUE(retime.Redo());
    rt = A::FindEditorAnimationTrack(retime.Timeline(), retimeTrack);
    EXPECT_FLOAT_EQ(rt->keyframes[2].time, 4.5f);

    A::EditorAnimationTimelineState reverse;
    const uint32 reverseTrack = addTrack(reverse);
    for (float t : {0.0f, 1.0f, 3.0f})
        ASSERT_NE(reverse.AddKeyframe(reverseTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(reverse.ReverseSelectedTrack(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(reverse.ReverseSelectedTrack(-1.0f));
    ASSERT_TRUE(reverse.ReverseSelectedTrack(3.0f));
    const A::EditorAnimationTrack* rev =
        A::FindEditorAnimationTrack(reverse.Timeline(), reverseTrack);
    ASSERT_NE(rev, nullptr);
    EXPECT_FLOAT_EQ(rev->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[1].time, 2.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[2].time, 3.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[0].value[0], 3.0f);
    EXPECT_TRUE(reverse.Undo());
    rev = A::FindEditorAnimationTrack(reverse.Timeline(), reverseTrack);
    EXPECT_FLOAT_EQ(rev->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[2].time, 3.0f);
    EXPECT_FLOAT_EQ(rev->keyframes[0].value[0], 0.0f);

    A::EditorAnimationTimelineState quantize;
    const uint32 quantizeTrack = addTrack(quantize);
    for (float t : {0.1f, 1.2f, 2.4f})
        ASSERT_NE(quantize.AddKeyframe(quantizeTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(quantize.QuantizeSelectedTrack(0.0f));
    ASSERT_TRUE(quantize.QuantizeSelectedTrack(0.5f));
    const A::EditorAnimationTrack* qt =
        A::FindEditorAnimationTrack(quantize.Timeline(), quantizeTrack);
    ASSERT_NE(qt, nullptr);
    ASSERT_EQ(qt->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(qt->keyframes[0].time, 0.0f);
    EXPECT_FLOAT_EQ(qt->keyframes[1].time, 1.0f);
    EXPECT_FLOAT_EQ(qt->keyframes[2].time, 2.5f);
    EXPECT_TRUE(quantize.Undo());

    A::EditorAnimationTimelineState reduce;
    const uint32 reduceTrack = addTrack(reduce);
    for (float t : {0.0f, 1.0f, 2.0f})
        ASSERT_NE(reduce.AddKeyframe(reduceTrack, t, {t, 0, 0, 1}), 0u);
    EXPECT_FALSE(reduce.ReduceSelectedTrack(-1.0f));
    ASSERT_TRUE(reduce.ReduceSelectedTrack(0.01f));
    const A::EditorAnimationTrack* red =
        A::FindEditorAnimationTrack(reduce.Timeline(), reduceTrack);
    ASSERT_NE(red, nullptr);
    EXPECT_EQ(red->keyframes.size(), 2u);
    EXPECT_TRUE(reduce.Undo());
    red = A::FindEditorAnimationTrack(reduce.Timeline(), reduceTrack);
    EXPECT_EQ(red->keyframes.size(), 3u);

    A::EditorAnimationTimelineState noReduce;
    const uint32 noReduceTrack = addTrack(noReduce);
    for (float t : {0.0f, 1.0f, 2.0f})
        ASSERT_NE(noReduce.AddKeyframe(
                      noReduceTrack, t,
                      {t == 1.0f ? 100.0f : 0.0f, 0, 0, 1}),
                  0u);
    EXPECT_FALSE(noReduce.ReduceSelectedTrack(0.01f));
    EXPECT_EQ(A::FindEditorAnimationTrack(noReduce.Timeline(), noReduceTrack)
                  ->keyframes.size(),
              3u);
}

TEST(EditorAnimationTimelineState, TrackFlagCommandsAndLockGating) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackA =
        state.AddTrack("A", Engine::AnimationPropertyType::Float);
    const uint32 trackB =
        state.AddTrack("B", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackA, 0u);
    ASSERT_NE(trackB, 0u);
    const uint32 keyA1 = state.AddKeyframe(trackA, 0.0f, {0, 0, 0, 1});
    const uint32 keyA2 = state.AddKeyframe(trackA, 1.0f, {1, 0, 0, 1});
    const uint32 keyB1 = state.AddKeyframe(trackB, 0.0f, {0, 0, 0, 1});
    ASSERT_NE(keyA1, 0u);
    ASSERT_NE(keyA2, 0u);
    ASSERT_NE(keyB1, 0u);

    // Mute: toggles, rejects unchanged/unknown, undo/redo round trips.
    EXPECT_FALSE(state.SetTrackMuted(trackA, false));
    ASSERT_TRUE(state.SetTrackMuted(trackA, true));
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)->muted);
    EXPECT_FALSE(state.SetTrackMuted(trackA, true));
    EXPECT_FALSE(state.SetTrackMuted(999u, true));
    ASSERT_TRUE(state.Undo());
    EXPECT_FALSE(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)->muted);
    ASSERT_TRUE(state.Redo());
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)->muted);

    // Solo.
    EXPECT_FALSE(state.SetTrackSolo(trackB, false));
    ASSERT_TRUE(state.SetTrackSolo(trackB, true));
    EXPECT_TRUE(A::FindEditorAnimationTrack(state.Timeline(), trackB)->solo);
    EXPECT_FALSE(state.SetTrackSolo(trackB, true));
    EXPECT_FALSE(state.SetTrackSolo(999u, true));

    // Lock.
    EXPECT_FALSE(state.IsTrackLocked(trackA));
    EXPECT_FALSE(state.SetTrackLocked(trackA, false));
    ASSERT_TRUE(state.SetTrackLocked(trackA, true));
    EXPECT_TRUE(state.IsTrackLocked(trackA));
    EXPECT_FALSE(state.IsTrackLocked(trackB));
    EXPECT_FALSE(state.SetTrackLocked(trackA, true));
    EXPECT_FALSE(state.SetTrackLocked(999u, true));

    // Locked tracks reject every track/keyframe edit until unlocked.
    EXPECT_EQ(state.AddKeyframe(trackA, 2.0f, {2, 0, 0, 1}), 0u);
    EXPECT_FALSE(state.RemoveKeyframe(trackA, keyA1));
    EXPECT_FALSE(state.MoveKeyframe(trackA, keyA1, 0.5f));
    EXPECT_FALSE(state.SetKeyframeValue(trackA, keyA1, {5, 0, 0, 1}));
    EXPECT_FALSE(state.RenameTrack(trackA, "C"));
    EXPECT_FALSE(state.SetTrackInterpolation(
        trackA, Engine::AnimationInterpolation::Smooth));
    ASSERT_TRUE(state.SelectTrack(trackA));
    EXPECT_FALSE(state.MoveSelectedTrack(1));
    EXPECT_FALSE(state.TrimSelectedTrack(0.0f, 1.0f));
    EXPECT_FALSE(state.SplitSelectedTrackAt(0.5f));
    EXPECT_FALSE(state.RetimeSelectedTrack(2.0f, 0.0f));
    EXPECT_FALSE(state.ReverseSelectedTrack(1.0f));
    EXPECT_FALSE(state.QuantizeSelectedTrack(0.1f));
    EXPECT_FALSE(state.ReduceSelectedTrack(0.01f));
    EXPECT_FALSE(state.SnapSelectedTrackToFrames());
    EXPECT_FALSE(state.DeleteSelectedTrack());
    ASSERT_TRUE(state.SelectKeyframe(trackA, keyA1));
    EXPECT_FALSE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Linear));
    EXPECT_FALSE(state.SetSelectedKeyframeTangentHandles({1, 0, 0, 0},
                                                          {1, 0, 0, 0}));
    ASSERT_EQ(state.Timeline().tracks.size(), 2u);
    const A::EditorAnimationTrack* a =
        A::FindEditorAnimationTrack(state.Timeline(), trackA);
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->name, "A");
    ASSERT_EQ(a->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(a->keyframes[0].time, 0.0f);

    // Bulk operations skip the locked track but still edit the unlocked one.
    ASSERT_TRUE(state.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Linear));
    a = A::FindEditorAnimationTrack(state.Timeline(), trackA);
    EXPECT_EQ(a->keyframes[0].inMode, A::EditorAnimationTangentMode::Auto);
    const A::EditorAnimationTrack* b =
        A::FindEditorAnimationTrack(state.Timeline(), trackB);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(b->keyframes[0].inMode, A::EditorAnimationTangentMode::Linear);

    // Unlock: the same edits succeed again.
    ASSERT_TRUE(state.SetTrackLocked(trackA, false));
    EXPECT_FALSE(state.IsTrackLocked(trackA));
    EXPECT_TRUE(state.RenameTrack(trackA, "C"));
    EXPECT_NE(state.AddKeyframe(trackA, 2.0f, {2, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectTrack(trackA));
    EXPECT_TRUE(state.MoveSelectedTrack(1));
}

TEST(EditorAnimationTimelineState, RetimeTimelineAndSortEvents) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackA =
        state.AddTrack("A", Engine::AnimationPropertyType::Float);
    const uint32 trackB =
        state.AddTrack("B", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackA, 0u);
    ASSERT_NE(trackB, 0u);
    ASSERT_NE(state.AddKeyframe(trackA, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackA, 1.0f, {1, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackB, 2.0f, {2, 0, 0, 1}), 0u);
    state.Timeline().duration = 2.0f;
    ASSERT_NE(state.AddMarker(1.0f, "Marker"), 0u);
    ASSERT_NE(state.AddEvent(1.5f, "Late", ""), 0u);
    ASSERT_NE(state.AddEvent(0.5f, "Early", ""), 0u);
    ASSERT_NE(state.AddRange(1.0f, 2.0f, "Range"), 0u);

    // AddEvent keeps the event list time-sorted.
    ASSERT_EQ(state.Timeline().events.size(), 2u);
    EXPECT_EQ(state.Timeline().events[0].name, "Early");
    EXPECT_FLOAT_EQ(state.Timeline().events[0].time, 0.5f);
    EXPECT_EQ(state.Timeline().events[1].name, "Late");
    EXPECT_FLOAT_EQ(state.Timeline().events[1].time, 1.5f);

    // Identity and invalid arguments reject without pushing history.
    const size_t undoBefore = state.UndoDepth();
    EXPECT_FALSE(state.RetimeTimeline(1.0f, 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(0.0f, 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(-2.0f, 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(
        std::numeric_limits<float>::quiet_NaN(), 0.0f));
    EXPECT_FALSE(state.RetimeTimeline(
        1.0f, std::numeric_limits<float>::infinity()));
    // Negative key times reject and leave the timeline untouched.
    EXPECT_FALSE(state.RetimeTimeline(1.0f, -1.0f));
    EXPECT_EQ(state.UndoDepth(), undoBefore);
    EXPECT_FLOAT_EQ(state.Timeline().duration, 2.0f);
    EXPECT_FLOAT_EQ(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)
            ->keyframes[0].time,
        0.0f);

    // Retime by scale 2, offset 0.5: every time value and the duration scale.
    ASSERT_TRUE(state.RetimeTimeline(2.0f, 0.5f));
    const A::EditorAnimationTimeline& retimed = state.Timeline();
    const A::EditorAnimationTrack* a =
        A::FindEditorAnimationTrack(retimed, trackA);
    ASSERT_NE(a, nullptr);
    ASSERT_EQ(a->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(a->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(a->keyframes[1].time, 2.5f);
    const A::EditorAnimationTrack* b =
        A::FindEditorAnimationTrack(retimed, trackB);
    ASSERT_NE(b, nullptr);
    EXPECT_FLOAT_EQ(b->keyframes[0].time, 4.5f);
    ASSERT_EQ(retimed.markers.size(), 1u);
    EXPECT_FLOAT_EQ(retimed.markers[0].time, 2.5f);
    ASSERT_EQ(retimed.events.size(), 2u);
    EXPECT_EQ(retimed.events[0].name, "Early");
    EXPECT_FLOAT_EQ(retimed.events[0].time, 1.5f);
    EXPECT_EQ(retimed.events[1].name, "Late");
    EXPECT_FLOAT_EQ(retimed.events[1].time, 3.5f);
    ASSERT_EQ(retimed.ranges.size(), 1u);
    EXPECT_FLOAT_EQ(retimed.ranges[0].startTime, 2.5f);
    EXPECT_FLOAT_EQ(retimed.ranges[0].endTime, 4.5f);
    EXPECT_FLOAT_EQ(retimed.duration, 4.5f);
    EXPECT_TRUE(retimed.IsValid());

    // Undo restores every time value and the duration; redo re-applies.
    ASSERT_TRUE(state.Undo());
    EXPECT_FLOAT_EQ(state.Timeline().duration, 2.0f);
    EXPECT_FLOAT_EQ(
        A::FindEditorAnimationTrack(state.Timeline(), trackA)
            ->keyframes[0].time,
        0.0f);
    EXPECT_FLOAT_EQ(state.Timeline().markers[0].time, 1.0f);
    EXPECT_FLOAT_EQ(state.Timeline().ranges[0].endTime, 2.0f);
    ASSERT_TRUE(state.Redo());
    EXPECT_FLOAT_EQ(state.Timeline().duration, 4.5f);

    // A negative resulting duration rejects without pushing history.
    A::EditorAnimationTimelineState emptyState;
    ASSERT_NE(emptyState.AddTrack("Idle", Engine::AnimationPropertyType::Float),
              0u);
    emptyState.Timeline().duration = 1.0f;
    const size_t emptyUndo = emptyState.UndoDepth();
    EXPECT_FALSE(emptyState.RetimeTimeline(1.0f, -2.0f));
    EXPECT_FLOAT_EQ(emptyState.Timeline().duration, 1.0f);
    EXPECT_EQ(emptyState.UndoDepth(), emptyUndo);
    ASSERT_TRUE(emptyState.RetimeTimeline(2.0f, 0.5f));
    EXPECT_FLOAT_EQ(emptyState.Timeline().duration, 2.5f);
}

TEST(EditorAnimationTimelineState, MoveSelectedTrackReordersWithUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 a = state.AddTrack("A", Engine::AnimationPropertyType::Float);
    const uint32 b = state.AddTrack("B", Engine::AnimationPropertyType::Float);
    const uint32 c = state.AddTrack("C", Engine::AnimationPropertyType::Float);
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_NE(c, 0u);
    auto names = [&]() {
        std::vector<std::string> out;
        for (const A::EditorAnimationTrack& track : state.Timeline().tracks)
            out.push_back(track.name);
        return out;
    };
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "B", "C"}));

    ASSERT_TRUE(state.SelectTrack(b));
    EXPECT_FALSE(state.MoveSelectedTrack(0));
    ASSERT_TRUE(state.MoveSelectedTrack(-1));
    EXPECT_EQ(names(), (std::vector<std::string>{"B", "A", "C"}));
    EXPECT_EQ(state.GetSelection().trackId, b);
    EXPECT_FALSE(state.MoveSelectedTrack(-1)); // already at the top
    EXPECT_EQ(names(), (std::vector<std::string>{"B", "A", "C"}));
    ASSERT_TRUE(state.MoveSelectedTrack(1));
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "B", "C"}));
    ASSERT_TRUE(state.MoveSelectedTrack(1));
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "C", "B"}));
    EXPECT_FALSE(state.MoveSelectedTrack(1)); // already at the bottom
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "C", "B"}));

    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "B", "C"}));
    ASSERT_TRUE(state.Redo());
    EXPECT_EQ(names(), (std::vector<std::string>{"A", "C", "B"}));
    ASSERT_TRUE(state.Undo());
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(names(), (std::vector<std::string>{"B", "A", "C"}));
    EXPECT_TRUE(state.Timeline().IsValid());

    A::EditorAnimationTimelineState empty;
    EXPECT_FALSE(empty.MoveSelectedTrack(1));
    EXPECT_FALSE(empty.MoveSelectedTrack(-1));
    state.ClearSelection();
    EXPECT_FALSE(state.MoveSelectedTrack(1));
    EXPECT_FALSE(state.MoveSelectedTrack(-1));
}

TEST(EditorAnimationTimelineState, MarkerRangeSelectionMoveRenameAndUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 first = state.AddMarker(0.0f, "Start");
    const uint32 second = state.AddMarker(2.0f, "Mid");
    const uint32 rangeId = state.AddRange(0.0f, 1.0f, "Intro");
    ASSERT_NE(first, 0u);
    ASSERT_NE(second, 0u);
    ASSERT_NE(rangeId, 0u);
    auto markerTimes = [&]() {
        std::vector<float> out;
        for (const A::EditorAnimationMarker& marker :
             state.Timeline().markers)
            out.push_back(marker.time);
        return out;
    };

    EXPECT_FALSE(state.SelectMarker(999u));
    ASSERT_TRUE(state.SelectMarker(first));
    EXPECT_EQ(state.GetSelection().markerId, first);
    ASSERT_TRUE(state.MoveMarker(first, 5.0f));
    EXPECT_EQ(markerTimes(), (std::vector<float>{2.0f, 5.0f}));
    EXPECT_EQ(state.GetSelection().markerId, first);
    EXPECT_FALSE(state.MoveMarker(first, 5.0f)); // no-op
    EXPECT_FALSE(state.MoveMarker(999u, 1.0f));
    EXPECT_FALSE(state.MoveMarker(
        first, std::numeric_limits<float>::quiet_NaN()));
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(markerTimes(), (std::vector<float>{0.0f, 2.0f}));
    ASSERT_TRUE(state.Redo());
    EXPECT_EQ(markerTimes(), (std::vector<float>{2.0f, 5.0f}));

    ASSERT_TRUE(state.SetMarkerName(first, "Start Renamed"));
    auto markerName = [&]() {
        for (const A::EditorAnimationMarker& marker :
             state.Timeline().markers)
            if (marker.id == first) return marker.name;
        return std::string();
    };
    EXPECT_EQ(markerName(), "Start Renamed");
    EXPECT_FALSE(state.SetMarkerName(first, "")); // empty name rejected
    EXPECT_FALSE(state.SetMarkerName(first, "Start Renamed")); // no-op
    EXPECT_FALSE(state.SetMarkerName(999u, "Nope"));
    ASSERT_TRUE(state.Undo());
    EXPECT_EQ(markerName(), "Start");
    ASSERT_TRUE(state.Redo());

    EXPECT_FALSE(state.SelectRange(999u));
    ASSERT_TRUE(state.SelectRange(rangeId));
    EXPECT_EQ(state.GetSelection().rangeId, rangeId);
    ASSERT_TRUE(state.SetRange(rangeId, 0.5f, 1.5f));
    auto rangeSpan = [&]() {
        for (const A::EditorAnimationRange& range :
             state.Timeline().ranges) {
            if (range.id == rangeId)
                return std::pair<float, float>(range.startTime,
                                               range.endTime);
        }
        return std::pair<float, float>(-1.0f, -1.0f);
    };
    EXPECT_NEAR(rangeSpan().first, 0.5f, 1e-6f);
    EXPECT_NEAR(rangeSpan().second, 1.5f, 1e-6f);
    EXPECT_FALSE(state.SetRange(rangeId, 0.5f, 1.5f)); // no-op
    EXPECT_FALSE(state.SetRange(rangeId, 2.0f, 1.0f)); // inverted
    EXPECT_FALSE(state.SetRange(
        rangeId, std::numeric_limits<float>::quiet_NaN(), 1.0f));
    EXPECT_FALSE(state.SetRange(999u, 0.0f, 1.0f));
    ASSERT_TRUE(state.Undo());
    EXPECT_NEAR(rangeSpan().first, 0.0f, 1e-6f);
    ASSERT_TRUE(state.Redo());
    EXPECT_NEAR(rangeSpan().second, 1.5f, 1e-6f);
}

TEST(EditorAnimationFrames, FrameGridSnappingAndStepping) {
    namespace A = Engine::Animation;
    const float frameRate = 30.0f;
    const float frame = 1.0f / 30.0f;
    auto frameTime = [&](int n) { return static_cast<float>(n) * frame; };

    float32 snapped = -1.0f;
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.56f, frameRate,
                                                   snapped));
    EXPECT_NEAR(snapped, frameTime(17), 1e-6f);
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.52f, frameRate,
                                                   snapped));
    EXPECT_NEAR(snapped, frameTime(16), 1e-6f);
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.0f, frameRate,
                                                   snapped));
    EXPECT_FLOAT_EQ(snapped, 0.0f);
    EXPECT_FALSE(A::SnapEditorAnimationTimeToFrame(
        std::numeric_limits<float>::quiet_NaN(), frameRate, snapped));
    EXPECT_FALSE(A::SnapEditorAnimationTimeToFrame(1.0f, 0.0f, snapped));
    // snapped is still 0 from the last successful call; set a known value,
    // then verify failing calls leave it untouched.
    ASSERT_TRUE(A::SnapEditorAnimationTimeToFrame(0.56f, frameRate,
                                                   snapped));
    EXPECT_NEAR(snapped, frameTime(17), 1e-6f);
    EXPECT_FALSE(A::SnapEditorAnimationTimeToFrame(0.56f, 0.0f, snapped));
    EXPECT_NEAR(snapped, frameTime(17), 1e-6f); // untouched on failure

    float32 stepped = -1.0f;
    ASSERT_TRUE(A::StepEditorAnimationTimeByFrames(0.56f, frameRate, 3,
                                                   stepped));
    EXPECT_NEAR(stepped, frameTime(20), 1e-6f);
    ASSERT_TRUE(A::StepEditorAnimationTimeByFrames(0.56f, frameRate, -2,
                                                   stepped));
    EXPECT_NEAR(stepped, frameTime(15), 1e-6f);
    ASSERT_TRUE(A::StepEditorAnimationTimeByFrames(0.0f, frameRate, 1,
                                                   stepped));
    EXPECT_NEAR(stepped, frame, 1e-6f);
    EXPECT_FALSE(A::StepEditorAnimationTimeByFrames(1.0f, 0.0f, 1, stepped));
    EXPECT_FALSE(A::StepEditorAnimationTimeByFrames(
        std::numeric_limits<float>::infinity(), frameRate, 1, stepped));

    int64 frameIndex = -1;
    ASSERT_TRUE(A::EditorAnimationTimeToFrame(0.56f, frameRate,
                                              frameIndex));
    EXPECT_EQ(frameIndex, 16);
    ASSERT_TRUE(A::EditorAnimationFrameToTime(17, frameRate, stepped));
    EXPECT_NEAR(stepped, frameTime(17), 1e-6f);
    EXPECT_FALSE(A::EditorAnimationFrameToTime(17, -1.0f, stepped));

    A::EditorAnimationTrack track;
    track.id = 1u;
    track.name = "Frames";
    track.type = Engine::AnimationPropertyType::Float;
    A::EditorAnimationKeyframe a;
    a.id = 1u;
    a.time = 0.55f;
    a.dimension = 1u;
    A::EditorAnimationKeyframe b;
    b.id = 2u;
    b.time = 1.02f;
    b.dimension = 1u;
    track.keyframes = {a, b};
    A::SortEditorAnimationTrackKeyframes(track);
    ASSERT_TRUE(A::SnapEditorAnimationTrackToFrames(track, frameRate));
    EXPECT_NEAR(track.keyframes[0].time, frameTime(16), 1e-6f);
    EXPECT_NEAR(track.keyframes[1].time, frameTime(31), 1e-6f);
    EXPECT_TRUE(track.IsValid());
    EXPECT_FALSE(A::SnapEditorAnimationTrackToFrames(track, frameRate));
    EXPECT_FALSE(A::SnapEditorAnimationTrackToFrames(track, 0.0f));

    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("Snap", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.55f, {1, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 1.02f, {2, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.SnapSelectedTrackToFrames());
    const A::EditorAnimationTrack* snappedTrack =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(snappedTrack, nullptr);
    EXPECT_NEAR(snappedTrack->keyframes[0].time, frameTime(16), 1e-6f);
    EXPECT_TRUE(state.Undo());
    snappedTrack = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_NEAR(snappedTrack->keyframes[0].time, 0.55f, 1e-6f);
    EXPECT_TRUE(state.Redo());
    EXPECT_FALSE(state.SnapSelectedTrackToFrames()); // already snapped
    state.ClearSelection();
    EXPECT_FALSE(state.SnapSelectedTrackToFrames());
    // Add an unsnapped key so the all-tracks sweep has work to do.
    ASSERT_NE(state.AddKeyframe(trackId, 0.57f, {3, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectTrack(trackId));
    ASSERT_TRUE(state.SnapAllTracksToFrames());
    snappedTrack = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    // Sorted order: [16*frame, 17*frame, 31*frame].
    EXPECT_NEAR(snappedTrack->keyframes[1].time, frameTime(17), 1e-6f);
    EXPECT_TRUE(state.Undo());
    snappedTrack = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    EXPECT_NEAR(snappedTrack->keyframes[1].time, 0.57f, 1e-6f);

    float playhead = 0.56f;
    ASSERT_TRUE(state.SnapPlayheadToFrame(playhead));
    EXPECT_NEAR(playhead, frameTime(17), 1e-6f);
    ASSERT_TRUE(state.StepPlayheadByFrames(-1, playhead));
    EXPECT_NEAR(playhead, frameTime(16), 1e-6f);
    EXPECT_FALSE(state.SnapPlayheadToFrame(playhead)); // already on grid
    ASSERT_TRUE(state.StepPlayheadByFrames(2, playhead));
    EXPECT_NEAR(playhead, frameTime(18), 1e-6f);
}

TEST(EditorAnimationSampling, InterpolatesAndWrapsTime) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "X", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    track->interpolation = Engine::AnimationInterpolation::Linear;
    A::EditorAnimationKeyframe a;
    a.id = 1;
    a.time = 0.0f;
    a.value = {0.0f, 0, 0, 1};
    a.dimension = 1;
    A::EditorAnimationKeyframe b;
    b.id = 2;
    b.time = 2.0f;
    b.value = {10.0f, 0, 0, 1};
    b.dimension = 1;
    track->keyframes = {a, b};
    A::SortEditorAnimationTrackKeyframes(*track);
    float value = 0.0f;
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 1.0f, value));
    EXPECT_FLOAT_EQ(value, 5.0f);
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, -1.0f, value));
    EXPECT_FLOAT_EQ(value, 0.0f);
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 10.0f, value));
    EXPECT_FLOAT_EQ(value, 10.0f);
    EXPECT_FLOAT_EQ(A::WrapEditorAnimationTime(2.5f, 2.0f,
                                             Engine::AnimationLoopMode::Loop),
                    0.5f);
    EXPECT_FLOAT_EQ(A::WrapEditorAnimationTime(3.0f, 2.0f,
                                             Engine::AnimationLoopMode::PingPong),
                    1.0f);
    A::EditorAnimationTrack empty;
    EXPECT_FALSE(A::SampleEditorAnimationTrack(empty, 0.0f, value));
}

TEST(EditorAnimationMarkers, TrimSplitMarkersAndEvents) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "X", Engine::AnimationPropertyType::Float);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    for (float t : {0.0f, 1.0f, 2.0f, 3.0f}) {
        A::EditorAnimationKeyframe key;
        key.id = static_cast<uint32>(t * 10 + 1);
        key.time = t;
        key.value = {t, 0, 0, 1};
        key.dimension = 1;
        track->keyframes.push_back(key);
    }
    A::SortEditorAnimationTrackKeyframes(*track);
    EXPECT_TRUE(A::TrimEditorAnimationTrack(*track, 1.0f, 2.0f));
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 2.0f);

    A::EditorAnimationTrack left, right;
    ASSERT_TRUE(A::SplitEditorAnimationTrack(*track, 1.5f, left, right));
    EXPECT_EQ(left.keyframes.size(), 1u);
    EXPECT_EQ(right.keyframes.size(), 1u);

    const uint32 markerId = timeline.nextMarkerId++;
    A::EditorAnimationMarker marker;
    marker.id = markerId;
    marker.time = 1.5f;
    marker.name = "Mid";
    timeline.markers.push_back(marker);
    A::SortEditorAnimationMarkers(timeline.markers);
    EXPECT_TRUE(A::RemoveMarkersInRange(timeline.markers, 1.0f, 2.0f));
    EXPECT_TRUE(timeline.markers.empty());

    const uint32 eventId = timeline.nextEventId++;
    A::EditorAnimationEvent event;
    event.id = eventId;
    event.time = 1.25f;
    event.name = "Hit";
    timeline.events.push_back(event);
    const auto events = A::EventsAtTime(timeline.events, 1.25f);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].name, "Hit");
}

TEST(EditorAnimationRetiming, RetimeReverseQuantizeAndReduce) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "X", Engine::AnimationPropertyType::Float);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    track->interpolation = Engine::AnimationInterpolation::Linear;
    for (float t : {0.0f, 1.0f, 2.0f}) {
        A::EditorAnimationKeyframe key;
        key.id = static_cast<uint32>(t * 10 + 1);
        key.time = t;
        key.value = {t * 2.0f, 0, 0, 1};
        key.dimension = 1;
        track->keyframes.push_back(key);
    }
    A::SortEditorAnimationTrackKeyframes(*track);
    EXPECT_TRUE(A::RetimeEditorAnimationTrack(*track, 2.0f, 1.0f));
    ASSERT_EQ(track->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[2].time, 5.0f);

    EXPECT_TRUE(A::ReverseEditorAnimationTrack(*track, 6.0f));
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);

    EXPECT_TRUE(A::QuantizeEditorAnimationTrack(*track, 0.5f));
    for (const A::EditorAnimationKeyframe& key : track->keyframes)
        EXPECT_FLOAT_EQ(std::fmod(key.time, 0.5f), 0.0f);

    const size_t before = track->keyframes.size();
    EXPECT_TRUE(A::ReduceEditorAnimationTrack(*track, 100.0f));
    EXPECT_LE(track->keyframes.size(), before);
    EXPECT_GE(track->keyframes.size(), 2u);

    EXPECT_FALSE(A::RetimeEditorAnimationTrack(*track, 0.0f, 0.0f));
    EXPECT_FALSE(A::QuantizeEditorAnimationTrack(*track, 0.0f));
}

TEST(EditorAnimationPoseSampler, SamplesAndBlendsLayers) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.loopMode = Engine::AnimationLoopMode::Once;
    timeline.duration = 2.0f;
    const uint32 posTrack = A::AddEditorAnimationTrack(
        timeline, "Position", Engine::AnimationPropertyType::Vec3);
    const uint32 rotTrack = A::AddEditorAnimationTrack(
        timeline, "Rotation", Engine::AnimationPropertyType::Vec3);
    A::EditorAnimationTrack* pos = A::FindEditorAnimationTrack(timeline, posTrack);
    A::EditorAnimationTrack* rot = A::FindEditorAnimationTrack(timeline, rotTrack);
    ASSERT_NE(pos, nullptr);
    ASSERT_NE(rot, nullptr);
    pos->property = "position";
    pos->targetPath = "Root";
    rot->property = "rotation";
    rot->targetPath = "Root";
    pos->interpolation = Engine::AnimationInterpolation::Linear;
    rot->interpolation = Engine::AnimationInterpolation::Linear;
    {
        A::EditorAnimationKeyframe k0, k1;
        k0.id = 1; k0.time = 0.0f; k0.value = {0, 0, 0, 1}; k0.dimension = 3;
        k1.id = 2; k1.time = 2.0f; k1.value = {10, 0, 0, 1}; k1.dimension = 3;
        pos->keyframes = {k0, k1};
    }
    {
        A::EditorAnimationKeyframe k0;
        k0.id = 3; k0.time = 0.0f; k0.value = {0, 90, 0, 1}; k0.dimension = 3;
        rot->keyframes = {k0};
    }
    A::EditorAnimationPose pose;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);
    EXPECT_NEAR(pose.position.x, 5.0f, 1e-4f);
    EXPECT_FLOAT_EQ(pose.rotation.y, 90.0f);

    A::EditorAnimationTimeline second = timeline;
    A::EditorAnimationPoseLayer l1{&timeline, "Root", 1.0f, false};
    A::EditorAnimationPoseLayer l2{&second, "Root", 1.0f, false};
    A::EditorAnimationPose blended;
    ASSERT_TRUE(A::BlendEditorAnimationPoseLayers({l1, l2}, 1.0f, blended));
    EXPECT_NEAR(blended.position.x, 5.0f, 1e-4f);
}

TEST(EditorAnimationPoseSampler, SoloAndMuteSampling) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.loopMode = Engine::AnimationLoopMode::Once;
    timeline.duration = 2.0f;
    const uint32 posTrack = A::AddEditorAnimationTrack(
        timeline, "Position", Engine::AnimationPropertyType::Vec3);
    const uint32 rotTrack = A::AddEditorAnimationTrack(
        timeline, "Rotation", Engine::AnimationPropertyType::Vec3);
    A::EditorAnimationTrack* pos =
        A::FindEditorAnimationTrack(timeline, posTrack);
    A::EditorAnimationTrack* rot =
        A::FindEditorAnimationTrack(timeline, rotTrack);
    ASSERT_NE(pos, nullptr);
    ASSERT_NE(rot, nullptr);
    pos->property = "position";
    pos->targetPath = "Root";
    rot->property = "rotation";
    rot->targetPath = "Root";
    pos->interpolation = Engine::AnimationInterpolation::Linear;
    rot->interpolation = Engine::AnimationInterpolation::Linear;
    {
        A::EditorAnimationKeyframe k0, k1;
        k0.id = 1; k0.time = 0.0f; k0.value = {0, 0, 0, 1}; k0.dimension = 3;
        k1.id = 2; k1.time = 2.0f; k1.value = {10, 0, 0, 1}; k1.dimension = 3;
        pos->keyframes = {k0, k1};
    }
    {
        A::EditorAnimationKeyframe k0;
        k0.id = 3; k0.time = 0.0f; k0.value = {0, 90, 0, 1}; k0.dimension = 3;
        rot->keyframes = {k0};
    }

    A::EditorAnimationPose pose;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);

    // Solo on one track: only that track contributes.
    pos->solo = true;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_FALSE(pose.hasRotation);
    EXPECT_NEAR(pose.position.x, 5.0f, 1e-4f);

    // A second soloed track contributes again.
    rot->solo = true;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_TRUE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);

    // Mute wins over solo: a muted solo track is skipped, and the remaining
    // non-solo track is excluded because solo mode is active.
    rot->solo = false;
    pos->muted = true;
    EXPECT_FALSE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    pos->muted = false;
    pos->solo = false;

    // Mute alone excludes just that track.
    pos->muted = true;
    ASSERT_TRUE(A::SampleEditorAnimationPose(timeline, "Root", 1.0f, pose));
    EXPECT_FALSE(pose.hasPosition);
    EXPECT_TRUE(pose.hasRotation);

    // Solo on a track whose targetPath does not match samples nothing.
    pos->muted = false;
    rot->solo = true;
    EXPECT_FALSE(A::SampleEditorAnimationPose(timeline, "Other", 1.0f, pose));
}

TEST(EditorAnimationTimelineSerialization, RoundTripsTimeline) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimeline timeline;
    timeline.name = "Walk";
    timeline.duration = 2.0f;
    timeline.frameRate = 60.0f;
    const uint32 trackId = A::AddEditorAnimationTrack(
        timeline, "RootX", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    A::EditorAnimationTrack* track = A::FindEditorAnimationTrack(timeline, trackId);
    ASSERT_NE(track, nullptr);
    A::EditorAnimationTimelineState state;
    state.SetTimeline(timeline);
    const uint32 realTrack = state.Timeline().tracks.front().id;
    ASSERT_NE(state.AddKeyframe(realTrack, 1.0f, {3.0f, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.AddMarker(0.5f, "Step"));
    ASSERT_NE(state.AddRange(0.0f, 1.0f, "Intro"), 0u);
    ASSERT_NE(state.AddEvent(1.0f, "Hit", "payload"), 0u);
    timeline = state.Timeline();

    nlohmann::json json;
    ASSERT_TRUE(A::SerializeEditorAnimationTimelineToJson(timeline, json));
    A::EditorAnimationTimeline loaded;
    ASSERT_TRUE(A::DeserializeEditorAnimationTimelineFromJson(json, loaded));
    EXPECT_EQ(loaded.name, "Walk");
    EXPECT_FLOAT_EQ(loaded.duration, 2.0f);
    EXPECT_EQ(loaded.tracks.size(), 1u);
    EXPECT_EQ(loaded.tracks[0].keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(loaded.tracks[0].keyframes[0].value[0], 3.0f);
    EXPECT_EQ(loaded.markers.size(), 1u);
    EXPECT_EQ(loaded.ranges.size(), 1u);
    EXPECT_EQ(loaded.events.size(), 1u);
    EXPECT_EQ(loaded.events[0].payload, "payload");

    const std::string path = "anim_timeline_roundtrip.json";
    ASSERT_TRUE(A::SaveEditorAnimationTimelineToFile(timeline, path));
    A::EditorAnimationTimeline fileLoaded;
    ASSERT_TRUE(A::LoadEditorAnimationTimelineFromFile(path, fileLoaded));
    EXPECT_EQ(fileLoaded.tracks[0].keyframes.size(), 1u);

    nlohmann::json bad = json;
    bad["tracks"][0]["keyframes"][0]["dimension"] = 9;
    A::EditorAnimationTimeline rejected;
    EXPECT_FALSE(A::DeserializeEditorAnimationTimelineFromJson(bad, rejected));
}

TEST(EditorAnimationTangents, AutoTangentsAndHermiteSampling) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 1.0f, {2, 0, 0, 1}), 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 2.0f, {0, 0, 0, 1}), 0u);
    A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    track->interpolation = Engine::AnimationInterpolation::Smooth;
    ASSERT_TRUE(A::ComputeAutoAnimationTangents(*track));
    ASSERT_EQ(track->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(track->keyframes[0].outTangent[0], 2.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].inTangent[0], 0.0f);
    EXPECT_FLOAT_EQ(track->keyframes[1].outTangent[0], 0.0f);
    EXPECT_FLOAT_EQ(track->keyframes[2].inTangent[0], -2.0f);
    float value = 0.0f;
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 0.5f, value));
    EXPECT_NEAR(value, 1.25f, 1e-5f);
    ASSERT_TRUE(A::SampleEditorAnimationTrack(*track, 1.5f, value));
    EXPECT_NEAR(value, 1.25f, 1e-5f);

    track->keyframes[0].outMode = A::EditorAnimationTangentMode::Free;
    track->keyframes[0].outTangent[0] = 7.0f;
    ASSERT_TRUE(A::ComputeAutoAnimationTangents(*track));
    EXPECT_FLOAT_EQ(track->keyframes[0].outTangent[0], 7.0f);

    ASSERT_TRUE(A::ApplyAnimationTangentPreset(
        *track, A::EditorAnimationTangentMode::Linear));
    EXPECT_FLOAT_EQ(track->keyframes[0].outTangent[0], 0.0f);
    EXPECT_EQ(track->keyframes[0].outMode,
              A::EditorAnimationTangentMode::Linear);
    ASSERT_TRUE(A::ApplyAnimationTangentPreset(
        *track, A::EditorAnimationTangentMode::Auto));
    EXPECT_NEAR(track->keyframes[0].outTangent[0], 2.0f, 1e-5f);

    A::EditorAnimationTrack single;
    single.id = 7u;
    single.name = "Single";
    EXPECT_FALSE(A::ComputeAutoAnimationTangents(single));
    EXPECT_FALSE(A::ApplyAnimationTangentPreset(
        single, A::EditorAnimationTangentMode::Linear));
}

TEST(EditorAnimationTimelineState, KeyframeTangentModesHandlesAndUndo) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    const uint32 trackId =
        state.AddTrack("X", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 0.0f, {0, 0, 0, 1}), 0u);
    const uint32 midId =
        state.AddKeyframe(trackId, 1.0f, {2, 0, 0, 1});
    ASSERT_NE(midId, 0u);
    ASSERT_NE(state.AddKeyframe(trackId, 2.0f, {4, 0, 0, 1}), 0u);
    ASSERT_TRUE(state.SelectKeyframe(trackId, midId));
    A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(state.Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    A::EditorAnimationKeyframe* mid =
        A::FindEditorAnimationKeyframe(*track, midId);
    ASSERT_NE(mid, nullptr);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Auto));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 2.0f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 2.0f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);
    ASSERT_TRUE(state.Redo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 2.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Linear));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->inMode, A::EditorAnimationTangentMode::Linear);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Linear);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.0f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Auto);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 2.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Stepped));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Stepped);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 0.0f);

    ASSERT_TRUE(state.SetSelectedKeyframeTangentHandles(
        {0.5f, 0, 0, 0}, {1.5f, 0, 0, 0}));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->inMode, A::EditorAnimationTangentMode::Free);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Free);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.5f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 1.5f);
    EXPECT_FALSE(state.SetSelectedKeyframeTangentHandles(
        {std::numeric_limits<float>::quiet_NaN(), 0, 0, 0},
        {1.0f, 0, 0, 0}));
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.5f);
    EXPECT_FLOAT_EQ(mid->outTangent[0], 1.5f);
    ASSERT_TRUE(state.Undo());
    track = A::FindEditorAnimationTrack(state.Timeline(), trackId);
    mid = A::FindEditorAnimationKeyframe(*track, midId);
    EXPECT_EQ(mid->outMode, A::EditorAnimationTangentMode::Stepped);
    EXPECT_FLOAT_EQ(mid->inTangent[0], 0.0f);

    A::EditorAnimationTimelineState empty;
    EXPECT_FALSE(empty.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Linear));
    EXPECT_FALSE(empty.SetSelectedKeyframeTangentHandles(
        {0, 0, 0, 0}, {0, 0, 0, 0}));
    EXPECT_FALSE(empty.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Linear));

    A::EditorAnimationTimelineState single;
    const uint32 singleTrack =
        single.AddTrack("One", Engine::AnimationPropertyType::Float);
    const uint32 singleKey =
        single.AddKeyframe(singleTrack, 0.0f, {3, 0, 0, 1});
    ASSERT_NE(singleTrack, 0u);
    ASSERT_NE(singleKey, 0u);
    ASSERT_TRUE(single.SelectKeyframe(singleTrack, singleKey));
    ASSERT_TRUE(single.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Free));
    EXPECT_FALSE(single.SetSelectedKeyframeTangentMode(
        A::EditorAnimationTangentMode::Auto));
    A::EditorAnimationTrack* singleState =
        A::FindEditorAnimationTrack(single.Timeline(), singleTrack);
    A::EditorAnimationKeyframe* singleKeyState =
        A::FindEditorAnimationKeyframe(*singleState, singleKey);
    EXPECT_EQ(singleKeyState->outMode, A::EditorAnimationTangentMode::Free);
    EXPECT_FLOAT_EQ(singleKeyState->outTangent[0], 0.0f);
    ASSERT_TRUE(single.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Linear));
    singleState = A::FindEditorAnimationTrack(single.Timeline(), singleTrack);
    singleKeyState = A::FindEditorAnimationKeyframe(*singleState, singleKey);
    EXPECT_EQ(singleKeyState->outMode, A::EditorAnimationTangentMode::Linear);
    EXPECT_FALSE(single.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Auto));
    singleState = A::FindEditorAnimationTrack(single.Timeline(), singleTrack);
    singleKeyState = A::FindEditorAnimationKeyframe(*singleState, singleKey);
    EXPECT_EQ(singleKeyState->outMode, A::EditorAnimationTangentMode::Linear);

    A::EditorAnimationTimelineState all;
    const uint32 allTrack =
        all.AddTrack("All", Engine::AnimationPropertyType::Float);
    ASSERT_NE(all.AddKeyframe(allTrack, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(all.AddKeyframe(allTrack, 1.0f, {2, 0, 0, 1}), 0u);
    ASSERT_TRUE(all.ApplyTangentPresetToAllTracks(
        A::EditorAnimationTangentMode::Auto));
    const A::EditorAnimationTrack* allState =
        A::FindEditorAnimationTrack(all.Timeline(), allTrack);
    EXPECT_EQ(allState->keyframes[0].outMode,
              A::EditorAnimationTangentMode::Auto);
    EXPECT_FLOAT_EQ(allState->keyframes[0].outTangent[0], 2.0f);
    EXPECT_FLOAT_EQ(allState->keyframes[1].inTangent[0], 2.0f);
    ASSERT_TRUE(all.Undo());
    allState = A::FindEditorAnimationTrack(all.Timeline(), allTrack);
    EXPECT_FLOAT_EQ(allState->keyframes[0].outTangent[0], 0.0f);
    ASSERT_TRUE(all.Redo());
    allState = A::FindEditorAnimationTrack(all.Timeline(), allTrack);
    EXPECT_FLOAT_EQ(allState->keyframes[0].outTangent[0], 2.0f);
}

TEST(AnimationTimelinePanel, InitializesAndHidesByDefault) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    EXPECT_FALSE(panel.IsVisible());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());
    EXPECT_FALSE(panel.State().Timeline().tracks.empty());
}

TEST(AnimationTimelinePanel, RenameTrackInterpolationAndAddRange) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    ASSERT_EQ(panel.State().Timeline().tracks.size(), 1u);
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);

    // No selected track: all three commands reject without side effects.
    EXPECT_FALSE(panel.RenameSelectedTrack("Renamed"));
    EXPECT_FALSE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Smooth));
    EXPECT_FALSE(panel.AddRangeFromInputs("", 0.0f, 1.0f));
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Position");
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 0u);

    // Rename the selected track.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    ASSERT_TRUE(panel.RenameSelectedTrack("Translated"));
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Translated");
    EXPECT_EQ(panel.State().Timeline().tracks.front().id, trackId);
    EXPECT_TRUE(panel.State().CanUndo());
    // Same name / empty name / unknown selection reject and keep state.
    EXPECT_FALSE(panel.RenameSelectedTrack("Translated"));
    EXPECT_FALSE(panel.RenameSelectedTrack(""));
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    panel.State().ClearSelection();
    EXPECT_FALSE(panel.RenameSelectedTrack("Lost"));
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Translated");
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().tracks.front().name, "Position");

    // Track interpolation: default is Linear; setting Smooth then Step works,
    // setting the same value again rejects.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Linear);
    EXPECT_FALSE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Linear));
    ASSERT_TRUE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Smooth));
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Smooth);
    EXPECT_FALSE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Smooth));
    ASSERT_TRUE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Step));
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Step);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().tracks.front().interpolation,
              Engine::AnimationInterpolation::Smooth);

    // Add range: valid range is appended with the given name/bounds.
    ASSERT_TRUE(panel.AddRangeFromInputs("Walk", 0.5f, 2.0f));
    ASSERT_EQ(panel.State().Timeline().ranges.size(), 1u);
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Walk");
    EXPECT_FLOAT_EQ(panel.State().Timeline().ranges.front().startTime, 0.5f);
    EXPECT_FLOAT_EQ(panel.State().Timeline().ranges.front().endTime, 2.0f);
    ASSERT_TRUE(panel.AddRangeFromInputs("Run", 1.0f, 1.0f));
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 2u);
    EXPECT_FLOAT_EQ(panel.State().Timeline().ranges.back().startTime, 1.0f);
    // Invalid ranges: empty name, start > end, non-finite.
    EXPECT_FALSE(panel.AddRangeFromInputs("", 0.0f, 1.0f));
    EXPECT_FALSE(panel.AddRangeFromInputs("Bad", 2.0f, 1.0f));
    EXPECT_FALSE(panel.AddRangeFromInputs(
        "NaN", std::numeric_limits<float>::quiet_NaN(), 1.0f));
    EXPECT_FALSE(panel.AddRangeFromInputs(
        "Inf", 0.0f, std::numeric_limits<float>::infinity()));
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 2u);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().ranges.size(), 1u);
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Walk");
}

TEST(AnimationTimelinePanel, KeyframeSelectionMoveAndValue) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(panel.State().AddKeyframe(trackId, 0.0f, {1, 0, 0, 1}), 0u);
    ASSERT_NE(panel.State().AddKeyframe(trackId, 2.0f, {2, 0, 0, 1}), 0u);
    A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    const uint32 firstKey = track->keyframes.front().id;
    const uint32 secondKey = track->keyframes.back().id;
    ASSERT_NE(firstKey, secondKey);

    // No selected keyframe: both commands reject.
    EXPECT_FALSE(panel.MoveSelectedKeyframe(1.0f));
    EXPECT_FALSE(panel.SetSelectedKeyframeValue({5, 0, 0, 1}));

    // Selecting a track alone still has no keyframe selected.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    EXPECT_FALSE(panel.MoveSelectedKeyframe(1.0f));

    // Move the first key to 3.0: it sorts after the second key (2.0).
    ASSERT_TRUE(panel.State().SelectKeyframe(trackId, firstKey));
    ASSERT_TRUE(panel.MoveSelectedKeyframe(3.0f));
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 2u);
    EXPECT_EQ(track->keyframes[0].id, secondKey);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 2.0f);
    EXPECT_EQ(track->keyframes[1].id, firstKey);
    EXPECT_FLOAT_EQ(track->keyframes[1].time, 3.0f);
    EXPECT_EQ(panel.State().GetSelection().keyframeId, firstKey);
    // Non-finite time rejects without changing the key.
    EXPECT_FALSE(panel.MoveSelectedKeyframe(
        std::numeric_limits<float>::quiet_NaN()));

    // Undo restores the original order and time.
    ASSERT_TRUE(panel.State().Undo());
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    EXPECT_EQ(track->keyframes[0].id, firstKey);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 0.0f);

    // Value editing through the selected keyframe.
    ASSERT_TRUE(panel.State().SelectKeyframe(trackId, firstKey));
    ASSERT_TRUE(panel.SetSelectedKeyframeValue({9, 0.5f, -1, 1}));
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), trackId);
    A::EditorAnimationKeyframe* first =
        A::FindEditorAnimationKeyframe(*track, firstKey);
    ASSERT_NE(first, nullptr);
    EXPECT_FLOAT_EQ(first->value[0], 9.0f);
    EXPECT_FLOAT_EQ(first->value[1], 0.5f);
    EXPECT_FLOAT_EQ(first->value[2], -1.0f);
    EXPECT_FLOAT_EQ(first->value[3], 1.0f);
    // Non-finite used component rejects and leaves the value untouched.
    EXPECT_FALSE(panel.SetSelectedKeyframeValue(
        {std::numeric_limits<float>::quiet_NaN(), 0, 0, 1}));
    first = A::FindEditorAnimationKeyframe(
        *A::FindEditorAnimationTrack(panel.State().Timeline(), trackId),
        firstKey);
    EXPECT_FLOAT_EQ(first->value[0], 9.0f);
    // Undo restores the previous value.
    ASSERT_TRUE(panel.State().Undo());
    first = A::FindEditorAnimationKeyframe(
        *A::FindEditorAnimationTrack(panel.State().Timeline(), trackId),
        firstKey);
    ASSERT_NE(first, nullptr);
    EXPECT_FLOAT_EQ(first->value[0], 1.0f);
    EXPECT_FLOAT_EQ(first->value[1], 0.0f);
}

TEST(AnimationTimelinePanel, MarkerOrderAndDurationRecalc) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);

    // Fresh panel: duration 0 with no keys -> recalculation is a no-op that
    // pushes no undo history.
    ASSERT_FLOAT_EQ(panel.State().Timeline().duration, 0.0f);
    const size_t undoBefore = panel.State().UndoDepth();
    EXPECT_FALSE(panel.RecalculateTimelineDuration());
    EXPECT_EQ(panel.State().UndoDepth(), undoBefore);
    EXPECT_FLOAT_EQ(panel.State().Timeline().duration, 0.0f);

    // A key at 2.5 extends the content duration; recalculation grows the
    // duration, records one undo step, and a repeat is a no-op.
    ASSERT_NE(panel.State().AddKeyframe(trackId, 2.5f, {1, 0, 0, 1}), 0u);
    const size_t undoAfterKey = panel.State().UndoDepth();
    ASSERT_TRUE(panel.RecalculateTimelineDuration());
    EXPECT_FLOAT_EQ(panel.State().Timeline().duration, 2.5f);
    EXPECT_EQ(panel.State().UndoDepth(), undoAfterKey + 1u);
    EXPECT_FALSE(panel.RecalculateTimelineDuration());
    EXPECT_EQ(panel.State().UndoDepth(), undoAfterKey + 1u);
    // Undo reverts the duration but keeps the keyframe.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(panel.State().Timeline().duration, 0.0f);
    EXPECT_EQ(panel.State().Timeline().tracks.front().keyframes.size(), 1u);

    // AddMarker keeps the marker list time-sorted.
    ASSERT_NE(panel.State().AddMarker(2.0f, "Late"), 0u);
    ASSERT_NE(panel.State().AddMarker(0.5f, "Early"), 0u);
    ASSERT_NE(panel.State().AddMarker(1.0f, "Mid"), 0u);
    const auto& markers = panel.State().Timeline().markers;
    ASSERT_EQ(markers.size(), 3u);
    EXPECT_EQ(markers[0].name, "Early");
    EXPECT_FLOAT_EQ(markers[0].time, 0.5f);
    EXPECT_EQ(markers[1].name, "Mid");
    EXPECT_FLOAT_EQ(markers[1].time, 1.0f);
    EXPECT_EQ(markers[2].name, "Late");
    EXPECT_FLOAT_EQ(markers[2].time, 2.0f);
}

TEST(AnimationTimelinePanel, EventEditingAndRangeRename) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 hitId = panel.State().AddEvent(1.0f, "Hit", "payload0");
    const uint32 stepId = panel.State().AddEvent(2.0f, "Step", "");
    ASSERT_NE(hitId, 0u);
    ASSERT_NE(stepId, 0u);
    ASSERT_EQ(panel.State().Timeline().events.size(), 2u);

    // Nothing selected: all event/range editing commands reject.
    EXPECT_FALSE(panel.MoveSelectedEvent(3.0f));
    EXPECT_FALSE(panel.RenameSelectedEvent("Hit2"));
    EXPECT_FALSE(panel.SetSelectedEventPayload("payload1"));
    EXPECT_FALSE(panel.RenameSelectedRange("Walk"));
    EXPECT_FALSE(panel.State().SelectEvent(9999u));

    // Select the Hit event and move it past Step (2.5): list re-sorts.
    ASSERT_TRUE(panel.State().SelectEvent(hitId));
    ASSERT_TRUE(panel.MoveSelectedEvent(2.5f));
    {
        const auto& events = panel.State().Timeline().events;
        ASSERT_EQ(events.size(), 2u);
        EXPECT_EQ(events[0].id, stepId);
        EXPECT_FLOAT_EQ(events[0].time, 2.0f);
        EXPECT_EQ(events[1].id, hitId);
        EXPECT_FLOAT_EQ(events[1].time, 2.5f);
    }
    EXPECT_EQ(panel.State().GetSelection().eventId, hitId);
    // Same time / NaN reject without changing the event.
    EXPECT_FALSE(panel.MoveSelectedEvent(2.5f));
    EXPECT_FALSE(panel.MoveSelectedEvent(
        std::numeric_limits<float>::quiet_NaN()));

    // Rename and payload edit.
    ASSERT_TRUE(panel.RenameSelectedEvent("Hit2"));
    EXPECT_FALSE(panel.RenameSelectedEvent("Hit2")); // unchanged
    EXPECT_FALSE(panel.RenameSelectedEvent(""));      // empty
    ASSERT_TRUE(panel.SetSelectedEventPayload("payload1"));
    EXPECT_FALSE(panel.SetSelectedEventPayload("payload1"));
    {
        const auto& events = panel.State().Timeline().events;
        EXPECT_EQ(events[1].name, "Hit2");
        EXPECT_EQ(events[1].payload, "payload1");
    }
    // Undo reverts the payload edit; a second undo reverts the rename.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().events[1].payload, "payload0");
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().events[1].name, "Hit");

    // Range rename around the selected range.
    const uint32 rangeId = panel.State().AddRange(0.0f, 1.0f, "Intro");
    ASSERT_NE(rangeId, 0u);
    EXPECT_FALSE(panel.RenameSelectedRange("Walk")); // no range selected
    ASSERT_TRUE(panel.State().SelectRange(rangeId));
    ASSERT_TRUE(panel.RenameSelectedRange("Walk"));
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Walk");
    EXPECT_FALSE(panel.RenameSelectedRange("Walk"));
    EXPECT_FALSE(panel.RenameSelectedRange(""));
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().ranges.front().name, "Intro");
}

TEST(AnimationTimelinePanel, PlaybackSettingsFrameRateAndLoopMode) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    EXPECT_FLOAT_EQ(panel.State().Timeline().frameRate, 30.0f);
    EXPECT_EQ(panel.State().Timeline().loopMode, Engine::AnimationLoopMode::Once);

    // Unchanged / invalid values reject without history.
    const size_t undoStart = panel.State().UndoDepth();
    EXPECT_FALSE(panel.SetFrameRate(30.0f));
    EXPECT_FALSE(panel.SetFrameRate(0.0f));
    EXPECT_FALSE(panel.SetFrameRate(-24.0f));
    EXPECT_FALSE(panel.SetFrameRate(std::numeric_limits<float>::quiet_NaN()));
    EXPECT_EQ(panel.State().UndoDepth(), undoStart);
    EXPECT_FALSE(panel.SetLoopMode(Engine::AnimationLoopMode::Once));
    EXPECT_EQ(panel.State().UndoDepth(), undoStart);

    // Frame rate change is undoable and drives frame stepping.
    ASSERT_TRUE(panel.SetFrameRate(60.0f));
    EXPECT_FLOAT_EQ(panel.State().Timeline().frameRate, 60.0f);
    EXPECT_EQ(panel.State().UndoDepth(), undoStart + 1u);
    float playhead = 0.0f;
    EXPECT_TRUE(panel.State().StepPlayheadByFrames(1, playhead));
    EXPECT_NEAR(playhead, 1.0f / 60.0f, 1e-5f);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(panel.State().Timeline().frameRate, 30.0f);

    // Loop mode toggles through Loop and PingPong.
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::Loop));
    EXPECT_EQ(panel.State().Timeline().loopMode, Engine::AnimationLoopMode::Loop);
    EXPECT_FALSE(panel.SetLoopMode(Engine::AnimationLoopMode::Loop));
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::PingPong));
    EXPECT_EQ(panel.State().Timeline().loopMode,
              Engine::AnimationLoopMode::PingPong);
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_EQ(panel.State().Timeline().loopMode, Engine::AnimationLoopMode::Loop);
}

TEST(AnimationTimelinePanel, AddKeyToSelectedTrack) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 firstTrack = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(firstTrack, 0u);
    ASSERT_TRUE(panel.State().Timeline().tracks.front().keyframes.empty());
    const size_t undoStart = panel.State().UndoDepth();

    // No track selected: falls back to the first track.
    ASSERT_TRUE(panel.AddKeyToSelectedTrack(1.0f, 2.0f));
    const A::EditorAnimationTrack* track =
        A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack);
    ASSERT_NE(track, nullptr);
    ASSERT_EQ(track->keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(track->keyframes[0].time, 1.0f);
    EXPECT_FLOAT_EQ(track->keyframes[0].value[0], 2.0f);
    EXPECT_EQ(panel.State().UndoDepth(), undoStart + 1u);

    // With a second track selected the key lands there, not on the first.
    const uint32 secondTrack =
        panel.State().AddTrack("Second", Engine::AnimationPropertyType::Float);
    ASSERT_NE(secondTrack, 0u);
    ASSERT_TRUE(panel.State().SelectTrack(secondTrack));
    ASSERT_TRUE(panel.AddKeyToSelectedTrack(0.5f, 3.0f));
    const A::EditorAnimationTrack* second =
        A::FindEditorAnimationTrack(panel.State().Timeline(), secondTrack);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(second->keyframes.size(), 1u);
    EXPECT_FLOAT_EQ(second->keyframes[0].time, 0.5f);
    EXPECT_FLOAT_EQ(second->keyframes[0].value[0], 3.0f);
    track = A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack);
    EXPECT_EQ(track->keyframes.size(), 1u);

    // Non-finite time rejects.
    EXPECT_FALSE(panel.AddKeyToSelectedTrack(
        std::numeric_limits<float>::quiet_NaN(), 1.0f));
    // Locked selected track rejects.
    ASSERT_TRUE(panel.State().SetTrackLocked(secondTrack, true));
    EXPECT_FALSE(panel.AddKeyToSelectedTrack(2.0f, 4.0f));
    EXPECT_EQ(
        A::FindEditorAnimationTrack(panel.State().Timeline(), secondTrack)
            ->keyframes.size(),
        1u);

    // Undo the lock, then the in-order history rolls back both keys.
    ASSERT_TRUE(panel.State().Undo()); // unlock
    ASSERT_TRUE(panel.State().Undo()); // second-track key
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(panel.State().Timeline(), secondTrack)
            ->keyframes.empty());
    ASSERT_TRUE(panel.State().Undo()); // AddTrack("Second")
    EXPECT_EQ(panel.State().Timeline().tracks.size(), 1u);
    EXPECT_EQ(
        A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack)
            ->keyframes.size(),
        1u);
    ASSERT_TRUE(panel.State().Undo()); // first-track key
    EXPECT_TRUE(
        A::FindEditorAnimationTrack(panel.State().Timeline(), firstTrack)
            ->keyframes.empty());

    // Empty timeline (no tracks) rejects.
    panel.State().Timeline().tracks.clear();
    EXPECT_FALSE(panel.AddKeyToSelectedTrack(1.0f, 1.0f));
}

TEST(AnimationTimelinePanel, SampleSelectedTrackAtPlayhead) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);
    std::array<float32, 4> sampled{9, 9, 9, 9};

    // No selected track / empty track -> reject, output untouched.
    EXPECT_FALSE(panel.SampleSelectedTrackAt(0.0f, sampled));
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    EXPECT_FALSE(panel.SampleSelectedTrackAt(0.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 9.0f);

    // Two linear keys at 0 and 2: midpoint samples the average.
    ASSERT_NE(panel.State().AddKeyframe(trackId, 0.0f, {0, 0, 0, 1}), 0u);
    ASSERT_NE(panel.State().AddKeyframe(trackId, 2.0f, {10, 20, 0, 1}), 0u);
    panel.State().Timeline().duration = 2.0f;
    ASSERT_TRUE(panel.SampleSelectedTrackAt(1.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 5.0f);
    EXPECT_FLOAT_EQ(sampled[1], 10.0f);
    EXPECT_FLOAT_EQ(sampled[2], 0.0f);
    EXPECT_FLOAT_EQ(sampled[3], 1.0f);
    // Playhead defaults to 0 -> first key value.
    ASSERT_TRUE(panel.SampleSelectedTrackAtPlayhead(sampled));
    EXPECT_FLOAT_EQ(sampled[0], 0.0f);

    // Time wrapping follows the timeline loop mode.
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::Loop));
    ASSERT_TRUE(panel.SampleSelectedTrackAt(2.5f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 2.5f); // wrapped to 0.5 -> 2.5
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::PingPong));
    ASSERT_TRUE(panel.SampleSelectedTrackAt(2.5f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 7.5f); // ping-ponged to 1.5 -> 7.5

    // Step interpolation holds the previous key.
    ASSERT_TRUE(panel.State().SelectTrack(trackId));
    ASSERT_TRUE(panel.SetSelectedTrackInterpolation(
        Engine::AnimationInterpolation::Step));
    ASSERT_TRUE(panel.SampleSelectedTrackAt(1.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 0.0f);

    // Non-finite time rejects with untouched output.
    sampled = {9, 9, 9, 9};
    EXPECT_FALSE(panel.SampleSelectedTrackAt(
        std::numeric_limits<float>::quiet_NaN(), sampled));
    EXPECT_FLOAT_EQ(sampled[0], 9.0f);

    // Selecting a track without keys rejects.
    const uint32 emptyTrack =
        panel.State().AddTrack("Empty", Engine::AnimationPropertyType::Float);
    ASSERT_NE(emptyTrack, 0u);
    ASSERT_TRUE(panel.State().SelectTrack(emptyTrack));
    EXPECT_FALSE(panel.SampleSelectedTrackAt(1.0f, sampled));
    EXPECT_FLOAT_EQ(sampled[0], 9.0f);
}

TEST(AnimationTimelinePanel, PlaybackTransport) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    panel.State().Timeline().duration = 2.0f;
    EXPECT_FLOAT_EQ(panel.Playhead(), 0.0f);
    EXPECT_FALSE(panel.IsPlaying());

    // Invalid playhead rejects and leaves the current value untouched.
    EXPECT_FALSE(panel.SetPlayhead(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(panel.SetPlayhead(-0.25f));
    EXPECT_FLOAT_EQ(panel.Playhead(), 0.0f);
    EXPECT_FALSE(panel.AdvancePlayback(0.1f)); // not playing

    // Once: advances, rejects invalid dt, clamps at duration and stops.
    ASSERT_TRUE(panel.SetPlayhead(1.5f));
    ASSERT_TRUE(panel.TogglePlayback());
    EXPECT_TRUE(panel.IsPlaying());
    EXPECT_TRUE(panel.AdvancePlayback(0.25f));
    EXPECT_NEAR(panel.Playhead(), 1.75f, 1e-6f);
    const float32 beforeInvalid = panel.Playhead();
    EXPECT_FALSE(panel.AdvancePlayback(0.0f));
    EXPECT_FALSE(panel.AdvancePlayback(-0.1f));
    EXPECT_FALSE(panel.AdvancePlayback(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FLOAT_EQ(panel.Playhead(), beforeInvalid);
    EXPECT_TRUE(panel.AdvancePlayback(0.5f));
    EXPECT_NEAR(panel.Playhead(), 2.0f, 1e-6f);
    EXPECT_FALSE(panel.IsPlaying());
    EXPECT_FALSE(panel.AdvancePlayback(0.1f));
    EXPECT_NEAR(panel.Playhead(), 2.0f, 1e-6f);

    // Toggle at Once end restarts from zero; toggling again pauses.
    ASSERT_TRUE(panel.TogglePlayback());
    EXPECT_TRUE(panel.IsPlaying());
    EXPECT_NEAR(panel.Playhead(), 0.0f, 1e-6f);
    ASSERT_TRUE(panel.TogglePlayback());
    EXPECT_FALSE(panel.IsPlaying());
    EXPECT_FALSE(panel.AdvancePlayback(0.5f));

    // Loop wraps modulo the duration (including multi-duration dt).
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::Loop));
    ASSERT_TRUE(panel.SetPlayhead(1.5f));
    ASSERT_TRUE(panel.TogglePlayback());
    EXPECT_TRUE(panel.AdvancePlayback(0.75f));
    EXPECT_NEAR(panel.Playhead(), 0.25f, 1e-6f);
    EXPECT_TRUE(panel.IsPlaying());
    EXPECT_TRUE(panel.AdvancePlayback(4.25f));
    EXPECT_NEAR(panel.Playhead(), 0.5f, 1e-6f);

    // PingPong reflects at the end and preserves travel direction across
    // pause/resume (backward then forward after bouncing at zero).
    ASSERT_TRUE(panel.SetLoopMode(Engine::AnimationLoopMode::PingPong));
    ASSERT_TRUE(panel.SetPlayhead(0.0f));
    ASSERT_TRUE(panel.IsPlaying());
    ASSERT_TRUE(panel.AdvancePlayback(3.0f)); // 0 -> 3 reflects to 1, dir -1
    EXPECT_NEAR(panel.Playhead(), 1.0f, 1e-6f);
    ASSERT_TRUE(panel.AdvancePlayback(0.5f)); // 1 -> 0.5 backward
    EXPECT_NEAR(panel.Playhead(), 0.5f, 1e-6f);
    ASSERT_TRUE(panel.TogglePlayback()); // pause
    ASSERT_TRUE(panel.TogglePlayback()); // resume preserves direction
    ASSERT_TRUE(panel.AdvancePlayback(0.2f)); // 0.5 -> 0.3 backward
    EXPECT_NEAR(panel.Playhead(), 0.3f, 1e-6f);
    ASSERT_TRUE(panel.AdvancePlayback(0.5f)); // 0.3 -> bounce at 0 -> 0.2
    EXPECT_NEAR(panel.Playhead(), 0.2f, 1e-6f);
    ASSERT_TRUE(panel.AdvancePlayback(0.5f)); // forward 0.2 -> 0.7
    EXPECT_NEAR(panel.Playhead(), 0.7f, 1e-6f);

    // Zero/empty duration cannot start playback.
    A::AnimationTimelinePanel empty;
    empty.State().Timeline().duration = 0.0f;
    EXPECT_FALSE(empty.TogglePlayback());
    EXPECT_FALSE(empty.IsPlaying());
    EXPECT_FALSE(empty.AdvancePlayback(0.1f));
}

TEST(AnimationTimelinePanel, TimelineBarScrubbing) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    panel.State().Timeline().duration = 4.0f;
    EXPECT_FLOAT_EQ(panel.Playhead(), 0.0f);

    // Click mapping: quarter/edge positions clamp to [0, width] -> [0, duration].
    ASSERT_TRUE(panel.SetPlayheadFromTimelineBar(50.0f, 200.0f));
    EXPECT_NEAR(panel.Playhead(), 1.0f, 1e-6f);
    ASSERT_TRUE(panel.SetPlayheadFromTimelineBar(-10.0f, 200.0f));
    EXPECT_NEAR(panel.Playhead(), 0.0f, 1e-6f);
    ASSERT_TRUE(panel.SetPlayheadFromTimelineBar(500.0f, 200.0f));
    EXPECT_NEAR(panel.Playhead(), 4.0f, 1e-6f);

    // Invalid geometry/duration rejects and leaves the playhead untouched.
    const float32 before = panel.Playhead();
    EXPECT_FALSE(panel.SetPlayheadFromTimelineBar(
        std::numeric_limits<float>::quiet_NaN(), 200.0f));
    EXPECT_FALSE(panel.SetPlayheadFromTimelineBar(10.0f, 0.0f));
    EXPECT_FALSE(panel.SetPlayheadFromTimelineBar(10.0f, -5.0f));
    EXPECT_FALSE(panel.SetPlayheadFromTimelineBar(
        10.0f, std::numeric_limits<float>::infinity()));
    EXPECT_FLOAT_EQ(panel.Playhead(), before);
    A::AnimationTimelinePanel empty;
    empty.State().Timeline().duration = 0.0f;
    EXPECT_FALSE(empty.SetPlayheadFromTimelineBar(10.0f, 100.0f));
    EXPECT_FLOAT_EQ(empty.Playhead(), 0.0f);

    // Scrubbing while Once playback is active keeps playing mid-bar and stops
    // playback when the scrub lands at the end.
    panel.State().Timeline().loopMode = Engine::AnimationLoopMode::Once;
    ASSERT_TRUE(panel.SetPlayhead(0.5f));
    ASSERT_TRUE(panel.TogglePlayback());
    ASSERT_TRUE(panel.IsPlaying());
    ASSERT_TRUE(panel.SetPlayheadFromTimelineBar(100.0f, 200.0f));
    EXPECT_NEAR(panel.Playhead(), 2.0f, 1e-6f);
    EXPECT_TRUE(panel.IsPlaying());
    ASSERT_TRUE(panel.SetPlayheadFromTimelineBar(200.0f, 200.0f));
    EXPECT_NEAR(panel.Playhead(), 4.0f, 1e-6f);
    EXPECT_FALSE(panel.IsPlaying());
}

TEST(EditorAnimationTimeline, NavigatesPreviousNextKeyframesAndMarkers) {
    namespace A = Engine::Animation;
    A::EditorAnimationTimelineState state;
    A::EditorAnimationTimeline timeline;
    timeline.name = "Nav";
    timeline.duration = 5.0f;
    ASSERT_TRUE(state.SetTimeline(timeline));
    const uint32 trackA =
        state.AddTrack("A", Engine::AnimationPropertyType::Float);
    const uint32 trackB =
        state.AddTrack("B", Engine::AnimationPropertyType::Float);
    ASSERT_NE(trackA, 0u);
    ASSERT_NE(trackB, 0u);
    ASSERT_NE(state.AddKeyframe(trackA, 0.5f, std::array<float32, 4>{1, 0, 0, 1}),
              0u);
    ASSERT_NE(state.AddKeyframe(trackA, 2.0f, std::array<float32, 4>{2, 0, 0, 1}),
              0u);
    ASSERT_NE(state.AddKeyframe(trackB, 1.0f, std::array<float32, 4>{3, 0, 0, 1}),
              0u);
    ASSERT_NE(state.AddKeyframe(trackB, 3.0f, std::array<float32, 4>{4, 0, 0, 1}),
              0u);
    const auto& tl = state.Timeline();
    float32 t = -1.0f;
    EXPECT_FALSE(A::FindPreviousEditorAnimationKeyframeTime(tl, 0.5f, t));
    EXPECT_FLOAT_EQ(t, -1.0f);
    ASSERT_TRUE(A::FindNextEditorAnimationKeyframeTime(tl, 0.5f, t));
    EXPECT_FLOAT_EQ(t, 1.0f);
    ASSERT_TRUE(A::FindNextEditorAnimationKeyframeTime(tl, 1.0f, t));
    EXPECT_FLOAT_EQ(t, 2.0f);
    ASSERT_TRUE(A::FindPreviousEditorAnimationKeyframeTime(tl, 3.0f, t));
    EXPECT_FLOAT_EQ(t, 2.0f);
    t = 2.0f;
    EXPECT_FALSE(A::FindNextEditorAnimationKeyframeTime(tl, 3.0f, t));
    EXPECT_FLOAT_EQ(t, 2.0f);
    // Track restriction.
    ASSERT_TRUE(A::FindNextEditorAnimationKeyframeTime(tl, 0.5f, t, trackB));
    EXPECT_FLOAT_EQ(t, 1.0f);
    t = 9.0f;
    EXPECT_FALSE(A::FindPreviousEditorAnimationKeyframeTime(tl, 1.0f, t, trackB));
    EXPECT_FLOAT_EQ(t, 9.0f);

    // Muted track is skipped even when explicitly targeted.
    ASSERT_TRUE(state.SetTrackMuted(trackB, true));
    ASSERT_TRUE(A::FindNextEditorAnimationKeyframeTime(
        state.Timeline(), 0.5f, t));
    EXPECT_FLOAT_EQ(t, 2.0f);
    ASSERT_TRUE(A::FindPreviousEditorAnimationKeyframeTime(
        state.Timeline(), 3.0f, t));
    EXPECT_FLOAT_EQ(t, 2.0f);
    EXPECT_FALSE(A::FindNextEditorAnimationKeyframeTime(
        state.Timeline(), 0.5f, t, trackB));

    // Solo B excludes track A while muted is cleared.
    ASSERT_TRUE(state.SetTrackMuted(trackB, false));
    ASSERT_TRUE(state.SetTrackSolo(trackB, true));
    ASSERT_TRUE(A::FindNextEditorAnimationKeyframeTime(
        state.Timeline(), 0.0f, t));
    EXPECT_FLOAT_EQ(t, 1.0f);
    ASSERT_TRUE(A::FindPreviousEditorAnimationKeyframeTime(
        state.Timeline(), 3.0f, t));
    EXPECT_FLOAT_EQ(t, 1.0f);
    ASSERT_TRUE(state.SetTrackSolo(trackB, false));

    ASSERT_NE(state.AddMarker(1.5f, "M1"), 0u);
    ASSERT_NE(state.AddMarker(4.0f, "M2"), 0u);
    const auto& tl2 = state.Timeline();
    ASSERT_TRUE(A::FindNextEditorAnimationMarkerTime(tl2, 0.0f, t));
    EXPECT_FLOAT_EQ(t, 1.5f);
    ASSERT_TRUE(A::FindNextEditorAnimationMarkerTime(tl2, 1.5f, t));
    EXPECT_FLOAT_EQ(t, 4.0f);
    t = 4.0f;
    EXPECT_FALSE(A::FindNextEditorAnimationMarkerTime(tl2, 4.0f, t));
    EXPECT_FLOAT_EQ(t, 4.0f);
    ASSERT_TRUE(A::FindPreviousEditorAnimationMarkerTime(tl2, 4.0f, t));
    EXPECT_FLOAT_EQ(t, 1.5f);
    t = 1.5f;
    EXPECT_FALSE(A::FindPreviousEditorAnimationMarkerTime(tl2, 1.5f, t));
    EXPECT_FLOAT_EQ(t, 1.5f);

    // Invalid time/timeline fail closed without touching the output.
    t = 0.25f;
    EXPECT_FALSE(A::FindNextEditorAnimationKeyframeTime(
        tl2, std::numeric_limits<float>::quiet_NaN(), t));
    EXPECT_FALSE(A::FindNextEditorAnimationMarkerTime(
        tl2, std::numeric_limits<float>::infinity(), t));
    A::EditorAnimationTimeline broken = tl2;
    broken.duration = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(A::FindNextEditorAnimationKeyframeTime(broken, 0.0f, t));
    EXPECT_FALSE(A::FindNextEditorAnimationMarkerTime(broken, 0.0f, t));
    EXPECT_FLOAT_EQ(t, 0.25f);
}

TEST(AnimationTimelinePanel, JumpsToPreviousNextKeyframesAndMarkers) {
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    ASSERT_EQ(panel.State().Timeline().tracks.size(), 1u);
    const uint32 trackId = panel.State().Timeline().tracks.front().id;
    ASSERT_NE(trackId, 0u);
    ASSERT_NE(panel.State().AddKeyframe(
                  trackId, 0.5f, std::array<float32, 4>{1, 0, 0, 1}),
              0u);
    ASSERT_NE(panel.State().AddKeyframe(
                  trackId, 2.0f, std::array<float32, 4>{2, 0, 0, 1}),
              0u);

    EXPECT_FALSE(panel.JumpToPreviousKeyframe());
    EXPECT_FLOAT_EQ(panel.Playhead(), 0.0f);
    ASSERT_TRUE(panel.JumpToNextKeyframe());
    EXPECT_FLOAT_EQ(panel.Playhead(), 0.5f);
    ASSERT_TRUE(panel.JumpToNextKeyframe());
    EXPECT_FLOAT_EQ(panel.Playhead(), 2.0f);
    EXPECT_FALSE(panel.JumpToNextKeyframe());
    EXPECT_FLOAT_EQ(panel.Playhead(), 2.0f);
    ASSERT_TRUE(panel.JumpToPreviousKeyframe());
    EXPECT_FLOAT_EQ(panel.Playhead(), 0.5f);

    ASSERT_NE(panel.State().AddMarker(1.0f, "M1"), 0u);
    ASSERT_NE(panel.State().AddMarker(3.0f, "M2"), 0u);
    ASSERT_TRUE(panel.SetPlayhead(0.75f));
    ASSERT_TRUE(panel.JumpToNextMarker());
    EXPECT_FLOAT_EQ(panel.Playhead(), 1.0f);
    ASSERT_TRUE(panel.JumpToNextMarker());
    EXPECT_FLOAT_EQ(panel.Playhead(), 3.0f);
    EXPECT_FALSE(panel.JumpToNextMarker());
    EXPECT_FLOAT_EQ(panel.Playhead(), 3.0f);
    ASSERT_TRUE(panel.JumpToPreviousMarker());
    EXPECT_FLOAT_EQ(panel.Playhead(), 1.0f);

    // Jumping to the end keyframe during Once playback stops playback.
    panel.State().Timeline().duration = 2.0f;
    panel.State().Timeline().loopMode = Engine::AnimationLoopMode::Once;
    ASSERT_TRUE(panel.SetPlayhead(0.6f));
    ASSERT_TRUE(panel.TogglePlayback());
    ASSERT_TRUE(panel.IsPlaying());
    ASSERT_TRUE(panel.JumpToNextKeyframe());
    EXPECT_FLOAT_EQ(panel.Playhead(), 2.0f);
    EXPECT_FALSE(panel.IsPlaying());
}

TEST(EditorAnimationMarkers, CollectsEventsCrossedInDirection) {
    using namespace Engine;
    namespace A = Engine::Animation;
    const std::vector<A::EditorAnimationEvent> events = {
        A::EditorAnimationEvent{4u, 2.0f, "D", ""},
        A::EditorAnimationEvent{3u, 1.0f, "C", ""},
        A::EditorAnimationEvent{1u, 0.5f, "A", ""},
        A::EditorAnimationEvent{2u, 1.0f, "B", ""}};
    std::vector<A::EditorAnimationEvent> out;
    ASSERT_TRUE(A::CollectEditorAnimationEventsCrossed(events, 0.5f, 1.0f,
                                                       out));
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].name, "B");
    EXPECT_EQ(out[1].name, "C");
    ASSERT_TRUE(A::CollectEditorAnimationEventsCrossed(events, 0.0f, 0.5f,
                                                       out));
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].name, "A");
    ASSERT_TRUE(A::CollectEditorAnimationEventsCrossed(events, 1.0f, 2.0f,
                                                       out));
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].name, "D");
    ASSERT_TRUE(A::CollectEditorAnimationEventsCrossed(events, 2.0f, 0.5f,
                                                       out));
    ASSERT_EQ(out.size(), 3u);
    EXPECT_EQ(out[0].name, "A");
    EXPECT_EQ(out[1].name, "B");
    EXPECT_EQ(out[2].name, "C");
    out = {A::EditorAnimationEvent{9u, 9.0f, "Keep", ""}};
    ASSERT_TRUE(A::CollectEditorAnimationEventsCrossed(events, 1.0f, 1.0f,
                                                       out));
    EXPECT_TRUE(out.empty());
    out = {A::EditorAnimationEvent{9u, 9.0f, "Keep", ""}};
    EXPECT_FALSE(A::CollectEditorAnimationEventsCrossed(
        events, std::numeric_limits<float32>::quiet_NaN(), 1.0f, out));
    EXPECT_FALSE(A::CollectEditorAnimationEventsCrossed(
        events, 0.0f, std::numeric_limits<float32>::infinity(), out));
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].name, "Keep");
}

TEST(AnimationTimelinePanel, DispatchesEventsDuringOnceLoopPingPongAndRange) {
    using namespace Engine;
    namespace A = Engine::Animation;
    // Once: events fire when crossed, including the exact arrival endpoint.
    A::AnimationTimelinePanel once;
    once.State().Timeline().duration = 4.0f;
    ASSERT_NE(once.State().AddEvent(1.0f, "E1"), 0u);
    ASSERT_NE(once.State().AddEvent(2.5f, "E2"), 0u);
    std::vector<std::string> fired;
    once.SetAnimationEventCallback(
        [&](const A::EditorAnimationEvent& event) {
            fired.push_back(event.name);
        });
    ASSERT_TRUE(once.SetPlayhead(0.0f));
    ASSERT_TRUE(once.TogglePlayback());
    ASSERT_TRUE(once.AdvancePlayback(0.5f));
    EXPECT_TRUE(fired.empty());
    ASSERT_TRUE(once.AdvancePlayback(0.75f));
    ASSERT_EQ(fired.size(), 1u);
    EXPECT_EQ(fired[0], "E1");
    fired.clear();
    ASSERT_TRUE(once.AdvancePlayback(0.25f));
    EXPECT_TRUE(fired.empty());
    ASSERT_TRUE(once.AdvancePlayback(1.0f));
    ASSERT_EQ(fired.size(), 1u);
    EXPECT_EQ(fired[0], "E2");
    fired.clear();
    ASSERT_TRUE(once.AdvancePlayback(2.0f));
    EXPECT_TRUE(fired.empty());
    EXPECT_FALSE(once.IsPlaying());

    // Loop: events fire across wrap, including boundary events at start.
    A::AnimationTimelinePanel loop;
    loop.State().Timeline().duration = 4.0f;
    ASSERT_NE(loop.State().AddEvent(0.0f, "Start"), 0u);
    ASSERT_NE(loop.State().AddEvent(0.5f, "A"), 0u);
    ASSERT_NE(loop.State().AddEvent(3.5f, "B"), 0u);
    std::vector<std::string> loopFired;
    loop.SetAnimationEventCallback(
        [&](const A::EditorAnimationEvent& event) {
            loopFired.push_back(event.name);
        });
    ASSERT_TRUE(loop.SetLoopMode(AnimationLoopMode::Loop));
    ASSERT_TRUE(loop.SetPlayhead(0.0f));
    ASSERT_TRUE(loop.TogglePlayback());
    ASSERT_TRUE(loop.AdvancePlayback(0.5f));
    ASSERT_EQ(loopFired, (std::vector<std::string>{"A"}));
    loopFired.clear();
    ASSERT_TRUE(loop.AdvancePlayback(3.0f));
    ASSERT_EQ(loopFired, (std::vector<std::string>{"B"}));
    loopFired.clear();
    ASSERT_TRUE(loop.AdvancePlayback(0.5f));
    EXPECT_NEAR(loop.Playhead(), 0.0f, 1e-6f);
    ASSERT_EQ(loopFired, (std::vector<std::string>{"Start"}));
    loopFired.clear();
    ASSERT_TRUE(loop.AdvancePlayback(0.75f));
    ASSERT_EQ(loopFired, (std::vector<std::string>{"A"}));

    // PingPong: a reflected segment fires events crossed backward once.
    A::AnimationTimelinePanel ping;
    ping.State().Timeline().duration = 2.0f;
    ASSERT_NE(ping.State().AddEvent(1.6f, "Back"), 0u);
    std::vector<std::string> pingFired;
    ping.SetAnimationEventCallback(
        [&](const A::EditorAnimationEvent& event) {
            pingFired.push_back(event.name);
        });
    ASSERT_TRUE(ping.SetLoopMode(AnimationLoopMode::PingPong));
    ASSERT_TRUE(ping.SetPlayhead(1.8f));
    ASSERT_TRUE(ping.TogglePlayback());
    ASSERT_TRUE(ping.AdvancePlayback(0.7f));
    EXPECT_NEAR(ping.Playhead(), 1.5f, 1e-6f);
    ASSERT_EQ(pingFired, (std::vector<std::string>{"Back"}));

    // Playback range filters out events outside [start, end].
    A::AnimationTimelinePanel ranged;
    ranged.State().Timeline().duration = 4.0f;
    ASSERT_NE(ranged.State().AddEvent(0.5f, "OutLow"), 0u);
    ASSERT_NE(ranged.State().AddEvent(1.5f, "In"), 0u);
    ASSERT_NE(ranged.State().AddEvent(3.0f, "OutHigh"), 0u);
    std::vector<std::string> rangeFired;
    ranged.SetAnimationEventCallback(
        [&](const A::EditorAnimationEvent& event) {
            rangeFired.push_back(event.name);
        });
    ASSERT_TRUE(ranged.SetPlaybackRange(1.0f, 2.0f));
    ASSERT_TRUE(ranged.SetPlayhead(1.0f));
    ASSERT_TRUE(ranged.TogglePlayback());
    ASSERT_TRUE(ranged.AdvancePlayback(1.0f));
    EXPECT_FALSE(ranged.IsPlaying());
    ASSERT_EQ(rangeFired, (std::vector<std::string>{"In"}));

    // Clearing the callback is safe during subsequent playback.
    ranged.SetAnimationEventCallback({});
    ASSERT_TRUE(ranged.SetPlayhead(1.0f));
    ASSERT_TRUE(ranged.TogglePlayback());
    ASSERT_TRUE(ranged.AdvancePlayback(0.5f));
}

TEST(EditorAnimationSampling, AdvancesPlayheadInsideRange) {
    using namespace Engine;
    namespace A = Engine::Animation;
    float32 playhead = 2.0f;
    float32 direction = 1.0f;
    bool reachedEnd = false;

    // Loop [1,3]: 2 -> 2.5 -> wrap to 1.5 -> 1.25.
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, 1.0f, 3.0f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_NEAR(playhead, 2.5f, 1e-6f);
    EXPECT_FALSE(reachedEnd);
    EXPECT_FLOAT_EQ(direction, 1.0f);
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 1.0f, 1.0f, 3.0f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_NEAR(playhead, 1.5f, 1e-6f);
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 1.75f, 1.0f, 3.0f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_NEAR(playhead, 1.25f, 1e-6f);

    // Once stops exactly at rangeEnd and reports reachedEnd.
    playhead = 2.5f;
    direction = 1.0f;
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 1.0f, 1.0f, 3.0f, AnimationLoopMode::Once,
        reachedEnd));
    EXPECT_NEAR(playhead, 3.0f, 1e-6f);
    EXPECT_TRUE(reachedEnd);
    reachedEnd = false;
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, 1.0f, 3.0f, AnimationLoopMode::Once,
        reachedEnd));
    EXPECT_NEAR(playhead, 3.0f, 1e-6f);
    EXPECT_TRUE(reachedEnd);

    // PingPong reflects at rangeEnd and rangeStart with direction updates.
    playhead = 2.5f;
    direction = 1.0f;
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.75f, 1.0f, 3.0f, AnimationLoopMode::PingPong,
        reachedEnd));
    EXPECT_NEAR(playhead, 2.75f, 1e-6f);
    EXPECT_FLOAT_EQ(direction, -1.0f);
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, 1.0f, 3.0f, AnimationLoopMode::PingPong,
        reachedEnd));
    EXPECT_NEAR(playhead, 2.25f, 1e-6f);
    EXPECT_FLOAT_EQ(direction, -1.0f);
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 1.0f, 1.0f, 3.0f, AnimationLoopMode::PingPong,
        reachedEnd));
    EXPECT_NEAR(playhead, 1.25f, 1e-6f);
    ASSERT_TRUE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, 1.0f, 3.0f, AnimationLoopMode::PingPong,
        reachedEnd));
    EXPECT_NEAR(playhead, 1.25f, 1e-6f);
    EXPECT_FLOAT_EQ(direction, 1.0f);

    // Invalid inputs leave playhead/direction/reachedEnd untouched.
    playhead = 2.0f;
    direction = -1.0f;
    reachedEnd = true;
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.0f, 1.0f, 3.0f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, -0.1f, 1.0f, 3.0f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, std::numeric_limits<float>::quiet_NaN(), 1.0f,
        3.0f, AnimationLoopMode::Loop, reachedEnd));
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, -1.0f, 3.0f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, 2.0f, 2.0f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, 1.0f, 0.5f, AnimationLoopMode::Loop,
        reachedEnd));
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        playhead, direction, 0.5f, 3.0f, 3.0f, AnimationLoopMode::Loop,
        reachedEnd));
    float32 outsidePlayhead = 0.25f;
    float32 outsideDir = 1.0f;
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        outsidePlayhead, outsideDir, 0.5f, 1.0f, 3.0f,
        AnimationLoopMode::Loop, reachedEnd));
    EXPECT_FLOAT_EQ(outsidePlayhead, 0.25f);
    outsidePlayhead = 3.5f;
    EXPECT_FALSE(A::AdvanceEditorAnimationPlayheadInRange(
        outsidePlayhead, outsideDir, 0.5f, 1.0f, 3.0f,
        AnimationLoopMode::Loop, reachedEnd));
    EXPECT_FLOAT_EQ(outsidePlayhead, 3.5f);
    EXPECT_FLOAT_EQ(playhead, 2.0f);
    EXPECT_FLOAT_EQ(direction, -1.0f);
    EXPECT_TRUE(reachedEnd);
}

TEST(AnimationTimelinePanel, PlaybackRangeHonorsLoopOncePingPongAndSelectedRange) {
    using namespace Engine;
    namespace A = Engine::Animation;
    A::AnimationTimelinePanel panel;
    panel.State().Timeline().duration = 4.0f;
    EXPECT_FALSE(panel.HasPlaybackRange());
    EXPECT_FALSE(panel.SetPlaybackRange(
        std::numeric_limits<float>::quiet_NaN(), 2.0f));
    EXPECT_FALSE(panel.SetPlaybackRange(-1.0f, 2.0f));
    EXPECT_FALSE(panel.SetPlaybackRange(2.0f, 2.0f));
    EXPECT_FALSE(panel.SetPlaybackRange(3.0f, 1.0f));
    EXPECT_FALSE(panel.SetPlaybackRange(0.0f, 5.0f));
    EXPECT_FALSE(panel.HasPlaybackRange());

    ASSERT_TRUE(panel.SetPlaybackRange(1.0f, 3.0f));
    EXPECT_TRUE(panel.HasPlaybackRange());
    EXPECT_FLOAT_EQ(panel.PlaybackRangeStart(), 1.0f);
    EXPECT_FLOAT_EQ(panel.PlaybackRangeEnd(), 3.0f);
    EXPECT_FALSE(panel.SetPlaybackRange(0.0f, 5.0f));
    EXPECT_TRUE(panel.HasPlaybackRange());
    EXPECT_FLOAT_EQ(panel.PlaybackRangeStart(), 1.0f);
    EXPECT_FLOAT_EQ(panel.PlaybackRangeEnd(), 3.0f);

    // Loop wraps inside [1,3]: 2 -> 1.5.
    ASSERT_TRUE(panel.SetLoopMode(AnimationLoopMode::Loop));
    ASSERT_TRUE(panel.SetPlayhead(2.0f));
    ASSERT_TRUE(panel.TogglePlayback());
    ASSERT_TRUE(panel.AdvancePlayback(1.5f));
    EXPECT_NEAR(panel.Playhead(), 1.5f, 1e-6f);
    EXPECT_TRUE(panel.IsPlaying());

    // Once stops at rangeEnd and resumes from rangeStart.
    ASSERT_TRUE(panel.SetLoopMode(AnimationLoopMode::Once));
    ASSERT_TRUE(panel.SetPlayhead(2.5f));
    ASSERT_TRUE(panel.AdvancePlayback(1.0f));
    EXPECT_NEAR(panel.Playhead(), 3.0f, 1e-6f);
    EXPECT_FALSE(panel.IsPlaying());
    EXPECT_FALSE(panel.AdvancePlayback(0.5f));
    EXPECT_NEAR(panel.Playhead(), 3.0f, 1e-6f);
    ASSERT_TRUE(panel.TogglePlayback());
    EXPECT_TRUE(panel.IsPlaying());
    EXPECT_NEAR(panel.Playhead(), 1.0f, 1e-6f);
    ASSERT_TRUE(panel.AdvancePlayback(0.5f));
    EXPECT_NEAR(panel.Playhead(), 1.5f, 1e-6f);

    // Scrubbing to rangeEnd while Once-playing stops playback.
    ASSERT_TRUE(panel.SetPlayheadFromTimelineBar(150.0f, 200.0f));
    EXPECT_NEAR(panel.Playhead(), 3.0f, 1e-6f);
    EXPECT_FALSE(panel.IsPlaying());

    // PingPong reflects within the range.
    ASSERT_TRUE(panel.SetLoopMode(AnimationLoopMode::PingPong));
    ASSERT_TRUE(panel.SetPlayhead(2.5f));
    ASSERT_TRUE(panel.TogglePlayback());
    ASSERT_TRUE(panel.AdvancePlayback(0.75f));
    EXPECT_NEAR(panel.Playhead(), 2.75f, 1e-6f);
    ASSERT_TRUE(panel.AdvancePlayback(1.0f));
    EXPECT_NEAR(panel.Playhead(), 1.75f, 1e-6f);

    // Starting outside the range snaps to rangeStart; invalid time fails.
    ASSERT_TRUE(panel.TogglePlayback());
    ASSERT_FALSE(panel.IsPlaying());
    ASSERT_TRUE(panel.SetPlayhead(0.0f));
    ASSERT_TRUE(panel.TogglePlayback());
    EXPECT_NEAR(panel.Playhead(), 1.0f, 1e-6f);
    EXPECT_TRUE(panel.IsPlaying());
    const float32 beforeInvalidDt = panel.Playhead();
    EXPECT_FALSE(panel.AdvancePlayback(0.0f));
    EXPECT_FALSE(panel.AdvancePlayback(
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FLOAT_EQ(panel.Playhead(), beforeInvalidDt);

    // Selected range becomes the playback range; oversized range rejects
    // without replacing the existing range.
    ASSERT_TRUE(panel.TogglePlayback());
    ASSERT_FALSE(panel.IsPlaying());
    const uint32 walkId = panel.State().AddRange(1.5f, 3.5f, "Walk");
    ASSERT_NE(walkId, 0u);
    panel.State().ClearSelection();
    EXPECT_FALSE(panel.UseSelectedRangeForPlayback());
    ASSERT_TRUE(panel.State().SelectRange(walkId));
    ASSERT_TRUE(panel.UseSelectedRangeForPlayback());
    EXPECT_FLOAT_EQ(panel.PlaybackRangeStart(), 1.5f);
    EXPECT_FLOAT_EQ(panel.PlaybackRangeEnd(), 3.5f);
    const uint32 longId = panel.State().AddRange(2.0f, 6.0f, "Long");
    ASSERT_NE(longId, 0u);
    ASSERT_TRUE(panel.State().SelectRange(longId));
    EXPECT_FALSE(panel.UseSelectedRangeForPlayback());
    EXPECT_TRUE(panel.HasPlaybackRange());
    EXPECT_FLOAT_EQ(panel.PlaybackRangeStart(), 1.5f);
    EXPECT_FLOAT_EQ(panel.PlaybackRangeEnd(), 3.5f);

    // Clearing the range restores full-timeline looping.
    panel.ClearPlaybackRange();
    EXPECT_FALSE(panel.HasPlaybackRange());
    ASSERT_TRUE(panel.SetLoopMode(AnimationLoopMode::Loop));
    ASSERT_TRUE(panel.SetPlayhead(3.5f));
    ASSERT_TRUE(panel.TogglePlayback());
    ASSERT_TRUE(panel.AdvancePlayback(0.75f));
    EXPECT_NEAR(panel.Playhead(), 0.25f, 1e-6f);
    EXPECT_TRUE(panel.IsPlaying());

    A::AnimationTimelinePanel empty;
    empty.State().Timeline().duration = 0.0f;
    EXPECT_FALSE(empty.SetPlaybackRange(0.0f, 1.0f));
}

} // namespace
