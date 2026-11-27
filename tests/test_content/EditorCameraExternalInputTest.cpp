#include <gtest/gtest.h>

#include "Engine/Editor/EditorCamera.h"

TEST(EditorCameraExternalInput, AltLeftWithoutImGuiContextDoesNotCrash) {
    Engine::EditorCamera camera;
    camera.SetActive(true);
    camera.SetExternalInputMode(true);
    Engine::EditorCameraInput input;
    input.altHeld = true;
    input.leftDown = true;
    input.mouseDeltaX = 1.0f;
    camera.SetExternalInput(input);
    EXPECT_NO_THROW(camera.ProcessInput(0.016f));
}

TEST(EditorCameraExternalInput, ExternalModeDoesNotReadImGuiState) {
    Engine::EditorCamera camera;
    camera.SetActive(true);
    camera.SetExternalInputMode(true);
    Engine::EditorCameraInput input;
    input.altHeld = false;
    input.leftDown = false;
    input.keyW = true;
    camera.SetExternalInput(input);
    EXPECT_NO_THROW(camera.ProcessInput(0.016f));
}