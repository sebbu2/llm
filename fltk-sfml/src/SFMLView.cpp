#include "SFMLView.hpp"

#include <FL/Fl.H>
#include <FL/Fl_RGB_Image.H>
#include <FL/fl_draw.H>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>

SFMLView::SFMLView(int x, int y, int w, int h)
    : Fl_Widget(x, y, w, h),
      sprite(texture)
{
}

SFMLView::~SFMLView()
{
    Fl::remove_timeout(timerCallback, this);
    renderer.reset();
}

bool SFMLView::initialize()
{
    if (initialized)
        return true;

    if (!createRenderTarget(w(), h()))
        return false;

    const std::string spritePath =
        std::string(ASSET_DIR) + "/sprite.png";

    if (!texture.loadFromFile(spritePath))
    {
        std::cerr << "ERROR: Cannot load sprite: "
                  << spritePath << '\n';
        return false;
    }

    // resetRect=true is important if the sprite was constructed before
    // its texture was loaded: it updates the sprite's texture rectangle.
    sprite.setTexture(texture, true);
    sprite.setPosition({100.f, 100.f});
    sprite.setScale({0.25f, 0.25f});

    const auto bounds = sprite.getGlobalBounds();
    std::cout << "Sprite loaded: " << spritePath << '\n'
              << "Texture: " << texture.getSize().x << 'x'
              << texture.getSize().y << '\n'
              << "Sprite bounds: " << bounds.size.x << 'x'
              << bounds.size.y << '\n';

    initialized = true;
    previousFrame = std::chrono::steady_clock::now();

    // Render once immediately so the widget is not initially blank.
    render();

    Fl::add_timeout(1.0 / 60.0, timerCallback, this);
    return true;
}

bool SFMLView::createRenderTarget(int width, int height)
{
    const auto targetWidth = static_cast<unsigned>(std::max(1, width));
    const auto targetHeight = static_cast<unsigned>(std::max(1, height));

    try
    {
        // Recreate rather than resizing a native window. This is portable
        // across Windows, X11/Wayland Linux builds, and macOS.
        auto newRenderer = std::make_unique<sf::RenderTexture>(
            sf::Vector2u{targetWidth, targetHeight}
        );
        renderer = std::move(newRenderer);
        frameWidth = static_cast<int>(targetWidth);
        frameHeight = static_cast<int>(targetHeight);
        rgbPixels.resize(
            static_cast<std::size_t>(frameWidth) *
            static_cast<std::size_t>(frameHeight) * 3
        );
        return true;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "Could not create SFML render texture: "
                  << exception.what() << '\n';
        renderer.reset();
        return false;
    }
}

void SFMLView::draw()
{
    if (rgbPixels.empty() || frameWidth <= 0 || frameHeight <= 0)
    {
        fl_rectf(x(), y(), w(), h(), FL_DARK3);
        return;
    }

    // SFML supplies RGBA pixels; FL_RGB_Image receives an RGB buffer.
    Fl_RGB_Image image(
        rgbPixels.data(),
        frameWidth,
        frameHeight,
        3
    );
    image.draw(x(), y(), w(), h());
}

int SFMLView::handle(int event)
{
    switch (event)
    {
        case FL_FOCUS:
            setFocused(true);
            return 1;

        case FL_UNFOCUS:
            setFocused(false);
            return 1;

        case FL_KEYDOWN:
        case FL_SHORTCUT:
        {
            const int key = Fl::event_key();
            if (key == FL_Left || key == FL_Right ||
                key == FL_Up || key == FL_Down)
            {
                setKey(key, true);
                return 1;
            }
            break;
        }

        case FL_KEYUP:
        {
            const int key = Fl::event_key();
            if (key == FL_Left || key == FL_Right ||
                key == FL_Up || key == FL_Down)
            {
                setKey(key, false);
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
    if (!self->initialized)
        return;

    self->render();
    Fl::repeat_timeout(1.0 / 60.0, timerCallback, self);
}

void SFMLView::update(float deltaTime)
{
    if (!focused)
        return;

    sf::Vector2f movement{0.f, 0.f};
    if (left)  movement.x -= speed * deltaTime;
    if (right) movement.x += speed * deltaTime;
    if (up)    movement.y -= speed * deltaTime;
    if (down)  movement.y += speed * deltaTime;

    sprite.move(movement);

    const sf::FloatRect bounds = sprite.getGlobalBounds();
    const float maxX = std::max(0.f, static_cast<float>(frameWidth) - bounds.size.x);
    const float maxY = std::max(0.f, static_cast<float>(frameHeight) - bounds.size.y);

    sf::Vector2f position = sprite.getPosition();
    position.x = std::clamp(position.x, 0.f, maxX);
    position.y = std::clamp(position.y, 0.f, maxY);
    sprite.setPosition(position);
}

void SFMLView::copyFrameToRgb()
{
    const sf::Image frame = renderer->getTexture().copyToImage();
    const std::uint8_t* rgba = frame.getPixelsPtr();
    if (!rgba)
        return;

    const std::size_t pixelCount =
        static_cast<std::size_t>(frameWidth) *
        static_cast<std::size_t>(frameHeight);

    if (rgbPixels.size() != pixelCount * 3)
        rgbPixels.resize(pixelCount * 3);

    for (std::size_t i = 0; i < pixelCount; ++i)
    {
        rgbPixels[i * 3 + 0] = rgba[i * 4 + 0];
        rgbPixels[i * 3 + 1] = rgba[i * 4 + 1];
        rgbPixels[i * 3 + 2] = rgba[i * 4 + 2];
    }
}

void SFMLView::render()
{
    if (!initialized || !renderer)
        return;

    const auto now = std::chrono::steady_clock::now();
    float deltaTime = std::chrono::duration<float>(now - previousFrame).count();
    previousFrame = now;
    deltaTime = std::min(deltaTime, 0.05f);

    update(deltaTime);

    renderer->clear(sf::Color(38, 42, 50));
    renderer->draw(sprite);
    renderer->display();

    copyFrameToRgb();
    redraw();
}

void SFMLView::setKey(int key, bool pressed)
{
    switch (key)
    {
        case FL_Left:  left = pressed; break;
        case FL_Right: right = pressed; break;
        case FL_Up:    up = pressed; break;
        case FL_Down:  down = pressed; break;
        default: break;
    }
}

void SFMLView::setFocused(bool value)
{
    focused = value;
    if (!focused)
        clearKeys();
}

void SFMLView::clearKeys()
{
    left = right = up = down = false;
}

void SFMLView::resize(int x, int y, int width, int height)
{
    Fl_Widget::resize(x, y, width, height);

    if (!initialized)
        return;

    if (width <= 0 || height <= 0)
        return;

    if (width == frameWidth && height == frameHeight)
        return;

    if (createRenderTarget(width, height))
        render();
}
