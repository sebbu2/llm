#pragma once

#include <FL/Fl_Widget.H>
#include <SFML/Graphics.hpp>

#include "L2DModel.hpp"
#include "spine-sfml.h"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

enum class ModelType {
    Live2D,
    Spine
};

class SFMLView : public Fl_Widget
{
public:
    SFMLView(int x, int y, int w, int h);
    ~SFMLView() override;

    bool initialize();

    void draw() override;
    int handle(int event) override;
    void resize(int x, int y, int w, int h) override;

    void setFocused(bool focused);
    void setModelType(ModelType type);
    ModelType modelType() const { return currentModel; }

    // Allow external code (menus) to trigger a switch
    void switchModel();

private:
    // Off-screen SFML target (used for both Spine and as GL context source for Live2D)
    std::unique_ptr<sf::RenderTexture> renderer;

    // RGB buffer for FLTK display
    std::vector<unsigned char> rgbPixels;
    int frameWidth = 0;
    int frameHeight = 0;

    bool initialized = false;
    bool focused = false;
    ModelType currentModel = ModelType::Live2D;

    // --- Live2D ---
    bool live2dReady = false;
    std::unique_ptr<L2DModel> live2dModel;
    L2DAllocator* live2dAllocator = nullptr; // owned by CubismFramework

    // --- Spine ---
    bool spineReady = false;
    spine::SFMLTextureLoader* spineTextureLoader = nullptr;
    spine::Atlas* spineAtlas = nullptr;
    spine::SkeletonData* spineSkeletonData = nullptr;
    spine::Skeleton* spineSkeleton = nullptr;
    spine::AnimationStateData* spineAnimStateData = nullptr;
    spine::AnimationState* spineAnimState = nullptr;

    // Optional fallback sprite (used only if neither model loads)
    sf::Texture fallbackTexture;
    sf::Sprite fallbackSprite{fallbackTexture};

    std::chrono::steady_clock::time_point previousFrame{};

    static void timerCallback(void* userdata);

    bool createRenderTarget(int width, int height);
    bool initLive2D();
    bool initSpine();
    void update(float deltaTime);
    void render();
    void copyFrameToRgb();
    void drawLive2D();
    void drawSpine();
};
