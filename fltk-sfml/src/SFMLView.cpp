
#include "SFMLView.hpp"

#include <FL/x.H>

#include <algorithm>
#include <chrono>
#include <iostream>

SFMLView::SFMLView(int x, int y, int w, int h)
    : Fl_Window(x, y, w, h)
{
    // This is an embedded FLTK subwindow.
    // It does not create an independent top-level window.

    border(false);
}

SFMLView::~SFMLView()
{
    Fl::remove_timeout(timerCallback, this);

    if (renderer.isOpen())
        renderer.close();
}

void SFMLView::initialize()
{
    if (initialized)
        return;

    // Create SFML rendering context on the native FLTK window.
    renderer.create(
        static_cast<sf::WindowHandle>(os_id())
    );

    if (!renderer.isOpen())
    {
        std::cerr << "Could not initialize SFML renderer\n";
        return;
    }

    renderer.setVerticalSyncEnabled(true);

    if (!texture.loadFromFile("assets/sprite.png"))
    {
        std::cerr << "Could not load assets/sprite.png\n";
        return;
    }

    sprite.setTexture(texture);

    sprite.setPosition(100.f, 100.f);

    initialized = true;

    Fl::add_timeout(1.0 / 60.0, timerCallback, this);
}

void SFMLView::timerCallback(void* userdata)
{
    auto* self = static_cast<SFMLView*>(userdata);

    if (!self->initialized)
        return;

    self->render();

    Fl::repeat_timeout(
        1.0 / 60.0,
        timerCallback,
        self
    );
}

void SFMLView::update(float deltaTime)
{
    if (!focused)
        return;

    sf::Vector2f movement(0.f, 0.f);

    if (keyLeft)
        movement.x -= speed * deltaTime;

    if (keyRight)
        movement.x += speed * deltaTime;

    if (keyUp)
        movement.y -= speed * deltaTime;

    if (keyDown)
        movement.y += speed * deltaTime;

    sprite.move(movement);

    // Keep the sprite inside the rendering area.
    const auto bounds = sprite.getGlobalBounds();

    const float maxX = std::max(
        0.f,
        static_cast<float>(w()) - bounds.width
    );

    const float maxY = std::max(
        0.f,
        static_cast<float>(h()) - bounds.height
    );

    auto position = sprite.getPosition();

    position.x = std::clamp(position.x, 0.f, maxX);
    position.y = std::clamp(position.y, 0.f, maxY);

    sprite.setPosition(position);
}

void SFMLView::render()
{
    if (!initialized || !renderer.isOpen())
        return;

    static auto previous = std::chrono::steady_clock::now();

    const auto now = std::chrono::steady_clock::now();

    float deltaTime =
        std::chrono::duration<float>(now - previous).count();

    previous = now;

    // Avoid large jumps after application suspension.
    deltaTime = std::min(deltaTime, 0.05f);

    if (!renderer.setActive(true))
        return;

    update(deltaTime);

    renderer.clear(sf::Color(35, 39, 47));

    renderer.draw(sprite);

    renderer.display();
}

void SFMLView::setKeyState(int key, bool pressed)
{
    switch (key)
    {
        case FL_Left:
            keyLeft = pressed;
            break;

        case FL_Right:
            keyRight = pressed;
            break;

        case FL_Up:
            keyUp = pressed;
            break;

        case FL_Down:
            keyDown = pressed;
            break;
    }
}

int SFMLView::handle(int event)
{
    switch (event)
    {
        case FL_FOCUS:
            focused = true;
            return 1;

        case FL_UNFOCUS:
            focused = false;

            keyLeft = false;
            keyRight = false;
            keyUp = false;
            keyDown = false;

            return 1;

        case FL_KEYDOWN:
            setKeyState(Fl::event_key(), true);
            return 1;

        case FL_KEYUP:
            setKeyState(Fl::event_key(), false);
            return 1;

        case FL_HIDE:
            focused = false;
            return 1;

        default:
            break;
    }

    return Fl_Window::handle(event);
}

void SFMLView::resize(int x, int y, int w, int h)
{
    Fl_Window::resize(x, y, w, h);

    if (!initialized)
        return;

    // SFML shares the native window size managed by FLTK.
    // Update the SFML viewport without resizing the native window.
    sf::View view(
        sf::FloatRect(
            0.f,
            0.f,
            static_cast<float>(w),
            static_cast<float>(h)
        )
    );

    renderer.setView(view);
}

