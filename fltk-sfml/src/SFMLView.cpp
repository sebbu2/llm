
#include "SFMLView.hpp"

#include <algorithm>
#include <iostream>
#include <string>

#include <FL/platform.H>

#if defined(FLTK_USE_WIN32)
    #include <FL/win32.H>
#elif defined(FLTK_USE_X11)
    #include <FL/x11.H>
#endif

SFMLView::SFMLView(int x, int y, int w, int h)
    : Fl_Window(x, y, w, h),
      sprite(texture)
{
    border(false);
}

SFMLView::~SFMLView()
{
    Fl::remove_timeout(timerCallback, this);

    if (renderer.isOpen())
        renderer.close();
}

bool SFMLView::initialize()
{
    if (initialized)
        return true;

    if (!shown())
    {
        std::cerr << "SFMLView must be shown before initialization\n";
        return false;
    }

	// Obtain the native handle of the FLTK child window.
	sf::WindowHandle handle{};

#if defined(FLTK_USE_WIN32)
	handle = fl_win32_xid(this);
#elif defined(FLTK_USE_X11)
	handle = fl_x11_xid(this);
#else
	#error "This implementation currently supports FLTK Win32 and X11 only."
#endif

	if (!handle)
	{
		std::cerr << "Invalid native FLTK window handle\n";
		return false;
	}

	renderer.create(handle);

	if (!renderer.isOpen())
	{
		std::cerr << "SFML could not attach to the FLTK child window\n";
		return false;
	}

	std::cout << "SFML native handle: " << handle << '\n';
	std::cout << "SFML window size: "
		  << renderer.getSize().x << "x"
		  << renderer.getSize().y << '\n';

	renderer.setVerticalSyncEnabled(true);

	const std::string spritePath =
		std::string(ASSET_DIR) + "/sprite.png";

    if (!texture.loadFromFile(spritePath))
    {
        std::cerr << "Could not load " << spritePath << '\n';
        renderer.close();
        return false;
    }

	std::cout << "Texture size: "
          << texture.getSize().x << "x"
          << texture.getSize().y << '\n';
	  
    sprite.setTexture(texture);

    sprite.setPosition({100.f, 100.f});

    focused = false;
    initialized = true;

    previousFrame = std::chrono::steady_clock::now();

    Fl::add_timeout(1.0 / 60.0, timerCallback, this);

    return true;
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

    sf::Vector2f movement{0.f, 0.f};

    if (left)
        movement.x -= speed * deltaTime;

    if (right)
        movement.x += speed * deltaTime;

    if (up)
        movement.y -= speed * deltaTime;

    if (down)
        movement.y += speed * deltaTime;

    sprite.move(movement);

    const auto bounds = sprite.getGlobalBounds();

    const float maxX = std::max(
        0.f,
        static_cast<float>(w()) - bounds.size.x
    );

    const float maxY = std::max(
        0.f,
        static_cast<float>(h()) - bounds.size.y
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

    const auto now = std::chrono::steady_clock::now();

    float deltaTime =
        std::chrono::duration<float>(
            now - previousFrame
        ).count();

    previousFrame = now;

    deltaTime = std::min(deltaTime, 0.05f);

    if (!renderer.setActive(true))
    {
        std::cerr << "Cannot activate SFML context\n";
        return;
    }

    update(deltaTime);

    renderer.clear(sf::Color::Red);

    renderer.draw(sprite);

    renderer.display();
}

void SFMLView::setKeyState(int key, bool pressed)
{
    switch (key)
    {
        case FL_Left:
            left = pressed;
            break;

        case FL_Right:
            right = pressed;
            break;

        case FL_Up:
            up = pressed;
            break;

        case FL_Down:
            down = pressed;
            break;
    }
}

void SFMLView::clearKeys()
{
    left = false;
    right = false;
    up = false;
    down = false;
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
            clearKeys();
            return 1;

        case FL_HIDE:
            focused = false;
            clearKeys();
            return 1;

        case FL_PUSH:
            take_focus();
            return 1;

        case FL_KEYDOWN:
            setKeyState(Fl::event_key(), true);
            return 1;

        case FL_KEYUP:
            setKeyState(Fl::event_key(), false);
            return 1;

        default:
            break;
    }

    return Fl_Window::handle(event);
}

void SFMLView::resize(int x, int y, int w, int h)
{
    Fl_Window::resize(x, y, w, h);

    if (!initialized || !renderer.isOpen())
        return;

    // FLTK owns the native window dimensions.
    // Only update SFML's logical rendering view.

    const sf::Vector2u size = renderer.getSize();

    if (size.x == 0 || size.y == 0)
        return;

    renderer.setView(
        sf::View(
            sf::FloatRect(
                {0.f, 0.f},
                {
                    static_cast<float>(size.x),
                    static_cast<float>(size.y)
                }
            )
        )
    );
}
