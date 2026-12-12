#include "SFMLView.hpp"

#include <FL/Fl.H>
#include <FL/Fl_RGB_Image.H>
#include <FL/fl_draw.H>

#include <GL/glew.h>
#include <CubismFramework.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <fstream>
#include <string>

// -----------------------------------------------------------------------------
// Cubism file helpers (same as previous project)
// -----------------------------------------------------------------------------
namespace {
std::ifstream OpenFileWithFallback(const std::string& filePath) {
    std::ifstream file(filePath, std::ios::binary | std::ios::ate);
    if (file.is_open()) return file;

    constexpr const char* kPrefix = "FrameworkShaders/";
    constexpr size_t kPrefixLen = 17;
    if (filePath.rfind(kPrefix, 0) == 0) {
        std::string sdkShaderPath =
            "D:/CubismSdkForNative-5-r.5/Framework/src/Rendering/OpenGL/Shaders/Standard/" +
            filePath.substr(kPrefixLen);
        std::ifstream sdkFile(sdkShaderPath, std::ios::binary | std::ios::ate);
        if (sdkFile.is_open()) return sdkFile;
    }
    return std::ifstream{};
}

Csm::csmByte* LoadFileCallback(const std::string filePath, Csm::csmSizeInt* outSize) {
    std::ifstream file = OpenFileWithFallback(filePath);
    if (!file.is_open()) {
        std::cerr << "[LoadFileCallback] Failed to open: " << filePath << "\n";
        if (outSize) *outSize = 0;
        return nullptr;
    }
    const std::streamsize size = file.tellg();
    if (size <= 0) {
        std::cerr << "[LoadFileCallback] Invalid or empty file size: " << filePath << "\n";
        if (outSize) *outSize = 0;
        return nullptr;
    }
    file.seekg(0, std::ios::beg);
    auto* buffer = new Csm::csmByte[static_cast<size_t>(size)];
    if (!file.read(reinterpret_cast<char*>(buffer), size)) {
        delete[] buffer;
        if (outSize) *outSize = 0;
        return nullptr;
    }
    if (outSize) *outSize = static_cast<Csm::csmSizeInt>(size);	
    return buffer;
}

void LogCallback(const Csm::csmChar* message) {
    if (message) std::cout << message << std::endl;
}

void ReleaseBytesCallback(Csm::csmByte* byteData) {
    delete[] byteData;
}
} // namespace

// -----------------------------------------------------------------------------
// SFMLView
// -----------------------------------------------------------------------------

SFMLView::SFMLView(int x, int y, int w, int h)
    : Fl_Widget(x, y, w, h)
{
}

SFMLView::~SFMLView()
{
    Fl::remove_timeout(timerCallback, this);

    // Spine cleanup
    delete spineAnimState;
    delete spineAnimStateData;
    delete spineSkeleton;
    delete spineSkeletonData;
    delete spineAtlas;
    delete spineTextureLoader;

    // Live2D is cleaned up via CubismFramework::Dispose() in main
	live2dModel.reset();
    renderer.reset();
}

bool SFMLView::initialize()
{
    if (initialized)
        return true;

    if (!createRenderTarget(w(), h()))
        return false;

    // Activate the RenderTexture context so GLEW / Cubism can use it
    if (!renderer->setActive(true)) {
        std::cerr << "Failed to activate SFML RenderTexture OpenGL context\n";
        return false;
    }

    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
        std::cerr << "Failed to initialize GLEW on RenderTexture context\n";
        return false;
    }
    glGetError(); // clear GLEW noise

	if (!fallbackTexture.loadFromFile("resources/player.png")) {
        sf::Image fallbackImg({64u, 64u}, sf::Color::Cyan);
        (void)fallbackTexture.loadFromImage(fallbackImg);
    }
    fallbackSprite.setTexture(fallbackTexture, true);
    fallbackSprite.setScale({0.25f, 0.25f});
    fallbackSprite.setPosition({250.f, static_cast<float>(frameHeight) * 0.5f - 32.f});

    // Initialize Cubism Framework once
    static bool cubismStarted = false;
    if (!cubismStarted) {
        live2dAllocator = new L2DAllocator();
        Csm::CubismFramework::Option option;
        option.LogFunction = LogCallback;
        option.LoadFileFunction = LoadFileCallback;
        option.ReleaseBytesFunction = ReleaseBytesCallback;
        Csm::CubismFramework::StartUp(live2dAllocator, &option);
        Csm::CubismFramework::Initialize();
        cubismStarted = true;
    }

    live2dReady = initLive2D();
    spineReady  = initSpine();

    if (!live2dReady && !spineReady) {
        std::cerr << "Neither Live2D nor Spine model could be loaded\n";
        // still allow the view to run with a fallback
    }

    // Prefer Live2D if available, otherwise Spine
    if (live2dReady)
        currentModel = ModelType::Live2D;
    else if (spineReady)
        currentModel = ModelType::Spine;
	
	renderer->resetGLStates();

    initialized = true;
    previousFrame = std::chrono::steady_clock::now();

    render();
    Fl::add_timeout(1.0 / 60.0, timerCallback, this);
    return true;
}

bool SFMLView::createRenderTarget(int width, int height)
{
    const auto targetWidth  = static_cast<unsigned>(std::max(1, width));
    const auto targetHeight = static_cast<unsigned>(std::max(1, height));

    try {
        auto newRenderer = std::make_unique<sf::RenderTexture>(
            sf::Vector2u{targetWidth, targetHeight}
        );
        // Request a deeper context if possible
        renderer = std::move(newRenderer);
        frameWidth  = static_cast<int>(targetWidth);
        frameHeight = static_cast<int>(targetHeight);
        rgbPixels.resize(static_cast<std::size_t>(frameWidth) *
                         static_cast<std::size_t>(frameHeight) * 3);
        return true;
    }
    catch (const std::exception& e) {
        std::cerr << "Could not create SFML render texture: " << e.what() << '\n';
        renderer.reset();
        return false;
    }
}

bool SFMLView::initLive2D()
{
    // Make sure we are on the correct context
    if (!renderer || !renderer->setActive(true))
        return false;

    live2dModel = std::make_unique<L2DModel>();
	if (!live2dModel->LoadAssets("resources/Haru/runtime/", "haru.model3.json")) {
		live2dModel.reset();
		std::cerr << "Failed to load Live2D model\n";
		return false;
	}
    std::cout << "Live2D model loaded\n";
    return true;
}

bool SFMLView::initSpine()
{
    try {
        spineTextureLoader = new spine::SFMLTextureLoader();
        spineAtlas = new spine::Atlas("data/spineboy-pma.atlas", spineTextureLoader);

        spine::SkeletonBinary binary(*spineAtlas);
        spineSkeletonData = binary.readSkeletonDataFile("data/spineboy-pro.skel");
        if (!spineSkeletonData) {
            std::cerr << "Failed to load Spine skeleton data\n";
            return false;
        }

        spineSkeleton = new spine::Skeleton(*spineSkeletonData);
        spineAnimStateData = new spine::AnimationStateData(*spineSkeletonData);
        spineAnimStateData->setDefaultMix(0.2f);
        spineAnimState = new spine::AnimationState(*spineAnimStateData);

        // Position roughly matching previous project
        const float scale = 0.45f;
        spineSkeleton->setPosition(frameWidth * 0.7f, frameHeight * 0.85f);
        spineSkeleton->setScaleX(scale);
        spineSkeleton->setScaleY(scale);
        spineSkeleton->setupPose();

        spineAnimState->setAnimation(0, "portal", false);
        spineAnimState->addAnimation(0, "run", true, 0);

		spineAnimState->apply(*spineSkeleton);
        spineSkeleton->updateWorldTransform(spine::Physics_Update);

        std::cout << "Spine model loaded\n";
        return true;
    }
    catch (const std::exception& e) {
        std::cerr << "Spine init error: " << e.what() << '\n';
        return false;
    }
}

void SFMLView::draw()
{
    if (rgbPixels.empty() || frameWidth <= 0 || frameHeight <= 0) {
        fl_rectf(x(), y(), w(), h(), FL_DARK3);
        return;
    }

    Fl_RGB_Image image(rgbPixels.data(), frameWidth, frameHeight, 3);
    image.draw(x(), y(), w(), h());
}

int SFMLView::handle(int event)
{
    switch (event) {
        case FL_FOCUS:
            setFocused(true);
            return 1;
        case FL_UNFOCUS:
            setFocused(false);
            return 1;

        case FL_KEYDOWN:
        case FL_SHORTCUT: {
            const int key = Fl::event_key();
            if (key == FL_Tab) {
                switchModel();
                return 1;
            }
            break;
        }

        case FL_PUSH:
            take_focus();
            return 1;

        default:
            break;
    }
    return Fl_Widget::handle(event);
}

void SFMLView::timerCallback(void* userdata)
{
    auto* self = static_cast<SFMLView*>(userdata);
    if (!self->initialized) return;
    self->render();
    Fl::repeat_timeout(1.0 / 60.0, timerCallback, self);
}

void SFMLView::update(float deltaTime)
{
	if (focused && fallbackTexture.getSize().x > 0) {
        constexpr float moveSpeed = 300.f;
        sf::Vector2f movement(0.f, 0.f);
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Left))  movement.x -= moveSpeed * deltaTime;
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Right)) movement.x += moveSpeed * deltaTime;
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Up))    movement.y -= moveSpeed * deltaTime;
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Down))  movement.y += moveSpeed * deltaTime;

        fallbackSprite.move(movement);

        sf::Vector2f pos = fallbackSprite.getPosition();
        sf::FloatRect bounds = fallbackSprite.getGlobalBounds();
        float maxLeftSideX = std::max(0.f, (static_cast<float>(frameWidth) * 0.5f) - bounds.size.x);
        float maxBottomY   = std::max(0.f, static_cast<float>(frameHeight) - bounds.size.y);
        pos.x = std::clamp(pos.x, 0.f, maxLeftSideX);
        pos.y = std::clamp(pos.y, 0.f, maxBottomY);
        fallbackSprite.setPosition(pos);
    }
    if (currentModel == ModelType::Live2D && live2dReady) {
        live2dModel->Update(deltaTime);
    }
    else if (currentModel == ModelType::Spine && spineReady && spineAnimState && spineSkeleton) {
        spineAnimState->update(deltaTime);
        spineAnimState->apply(*spineSkeleton);
        spineSkeleton->update(deltaTime);
        spineSkeleton->updateWorldTransform(spine::Physics_Update);
    }
}

void SFMLView::drawLive2D()
{
    if (!live2dReady || !renderer) return;

    // Activate context and let Cubism draw into the current framebuffer
    // (the RenderTexture's FBO)
    renderer->setActive(true);
    glViewport(0, 0, frameWidth, frameHeight);

    // Clear with the same dark color
    glClearColor(0.15f, 0.17f, 0.22f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Live2D projection (same numbers as the pure-SFML version)
    live2dModel->Draw(frameWidth, frameHeight, 0.5f, -0.2f, 1.5f);
}

void SFMLView::drawSpine()
{
    if (!spineReady || !renderer || !spineSkeleton) return;

    renderer->setActive(true);
    renderer->resetGLStates();
    renderer->clear(sf::Color(38, 42, 50));
    spine::SFML_draw(*spineSkeleton, *renderer, true);
}

void SFMLView::render()
{
    if (!initialized || !renderer) return;

    const auto now = std::chrono::steady_clock::now();
    float deltaTime = std::chrono::duration<float>(now - previousFrame).count();
    previousFrame = now;
    deltaTime = std::min(deltaTime, 0.05f);

    update(deltaTime);

	if (currentModel == ModelType::Live2D && live2dReady) {
        drawLive2D();
        renderer->resetGLStates();
    }
    else if (currentModel == ModelType::Spine && spineReady) {
        drawSpine();
    }
    else {
        renderer->clear(sf::Color(38, 42, 50));
    }

    if (fallbackTexture.getSize().x > 0) {
        renderer->pushGLStates();
        renderer->draw(fallbackSprite);
        renderer->popGLStates();
    }

    renderer->display();

    copyFrameToRgb();
    redraw();
}

void SFMLView::copyFrameToRgb()
{
    if (!renderer) return;

    const sf::Image frame = renderer->getTexture().copyToImage();
    const std::uint8_t* rgba = frame.getPixelsPtr();
    if (!rgba) return;

    const std::size_t pixelCount =
        static_cast<std::size_t>(frameWidth) *
        static_cast<std::size_t>(frameHeight);

    if (rgbPixels.size() != pixelCount * 3)
        rgbPixels.resize(pixelCount * 3);

    for (std::size_t i = 0; i < pixelCount; ++i) {
        rgbPixels[i * 3 + 0] = rgba[i * 4 + 0];
        rgbPixels[i * 3 + 1] = rgba[i * 4 + 1];
        rgbPixels[i * 3 + 2] = rgba[i * 4 + 2];
    }
}

void SFMLView::setFocused(bool value)
{
    focused = value;
}

void SFMLView::setModelType(ModelType type)
{
    if (type == currentModel) return;
    if (type == ModelType::Live2D && !live2dReady) return;
    if (type == ModelType::Spine  && !spineReady)  return;

    currentModel = type;
	redraw();
	std::cout << (type == ModelType::Live2D ? "Switched to Live2D\n" : "Switched to Spine\n");
}

void SFMLView::switchModel()
{
    if (currentModel == ModelType::Live2D && spineReady)
        setModelType(ModelType::Spine);
    else if (currentModel == ModelType::Spine && live2dReady)
        setModelType(ModelType::Live2D);
}

void SFMLView::resize(int x, int y, int width, int height)
{
    Fl_Widget::resize(x, y, width, height);

    if (!initialized || width <= 0 || height <= 0) return;
    if (width == frameWidth && height == frameHeight) return;

    if (createRenderTarget(width, height)) {
        // Re-position Spine after resize
        if (spineSkeleton) {
            spineSkeleton->setPosition(frameWidth * 0.7f, frameHeight * 0.85f);
        }
        // Live2D projection is recalculated every frame from frameWidth/Height
        render();
    }
}
