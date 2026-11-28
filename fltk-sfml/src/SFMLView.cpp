
#include "SFMLView.hpp"

#include <FL/Fl.H>
#include <FL/platform.H>

#include <algorithm>
#include <iostream>
#include <string>

constexpr wchar_t SFMLView::WindowClassName[];

ATOM SFMLView::registerWindowClass()
{
    static ATOM atom = []()
    {
        WNDCLASSEXW wc{};

        wc.cbSize = sizeof(wc);

        wc.style =
            CS_OWNDC |
            CS_HREDRAW |
            CS_VREDRAW;

        wc.lpfnWndProc = windowProc;

        wc.hInstance = GetModuleHandleW(nullptr);

        wc.hCursor = LoadCursorW(
			nullptr,
			MAKEINTRESOURCEW(32512)
		);

        wc.hbrBackground = nullptr;

        wc.lpszClassName = WindowClassName;

        ATOM result = RegisterClassExW(&wc);

        if (!result &&
            GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
        {
            return static_cast<ATOM>(1);
        }

        return result;
    }();

    return atom;
}

LRESULT CALLBACK SFMLView::windowProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam
)
{
    switch (message)
    {
        case WM_ERASEBKGND:
            // SFML is responsible for painting this window.
            return 1;

        case WM_PAINT:
        {
            PAINTSTRUCT ps{};

            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);

            return 0;
        }

        case WM_SETFOCUS:
            // Keep keyboard focus in the FLTK parent.
            SetFocus(GetParent(hwnd));
            return 0;

        default:
            return DefWindowProcW(
                hwnd,
                message,
                wParam,
                lParam
            );
    }
}

SFMLView::SFMLView(int x, int y, int w, int h)
    : Fl_Widget(x, y, w, h),
      sprite(texture)
{
}

SFMLView::~SFMLView()
{
    Fl::remove_timeout(timerCallback, this);

    // Destroy the SFML context before destroying its HWND.
    if (renderer.isOpen())
        renderer.close();

    if (childWindow)
    {
        DestroyWindow(childWindow);
        childWindow = nullptr;
    }
}

bool SFMLView::initialize(HWND parent)
{
    if (initialized)
        return true;

    if (!parent || !IsWindow(parent))
    {
        std::cerr << "Invalid FLTK parent HWND\n";
        return false;
    }

    if (!registerWindowClass())
    {
        std::cerr << "RegisterClassExW failed: "
                  << GetLastError() << '\n';

        return false;
    }

    // Create a dedicated native Win32 child window.
    childWindow = CreateWindowExW(
        0,
        WindowClassName,
        L"",
        WS_CHILD |
        WS_VISIBLE |
        WS_CLIPSIBLINGS |
        WS_CLIPCHILDREN,
        x(),
        y(),
        std::max(1, w()),
        std::max(1, h()),
        parent,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr
    );

    if (!childWindow)
    {
        std::cerr << "CreateWindowExW failed: "
                  << GetLastError() << '\n';

        return false;
    }

    // Attach SFML to the dedicated HWND.
    renderer.create(
        static_cast<sf::WindowHandle>(childWindow)
    );

    if (!renderer.isOpen())
    {
        std::cerr << "SFML failed to create its OpenGL window\n";

        DestroyWindow(childWindow);
        childWindow = nullptr;

        return false;
    }

    if (!renderer.setActive(true))
    {
        std::cerr << "SFML could not activate OpenGL context\n";

        renderer.close();
        DestroyWindow(childWindow);
        childWindow = nullptr;

        return false;
    }

    renderer.setVerticalSyncEnabled(false);

    // Use an absolute path relative to the project directory.
    const std::string spritePath =
    std::string(ASSET_DIR) + "/sprite.png";

    const std::string spritePath =
    std::string(ASSET_DIR) + "/sprite.png";

	if (!texture.loadFromFile(spritePath))
	{
		std::cerr << "ERROR: Cannot load sprite: "
				  << spritePath << '\n';
		return;
	}
	else
	{
		std::cout << "Sprite loaded successfully: "
				  << spritePath << '\n';
	}
	sprite.setTexture(texture, true);
	sprite.setPosition({100.f, 100.f});
	sprite.setScale({0.25f, 0.25f});

	const auto bounds = sprite.getGlobalBounds();

	std::cout << "Sprite bounds: "
			  << bounds.size.x << " x "
			  << bounds.size.y << '\n';


    std::cout << "SFML HWND: " << childWindow << '\n';

    std::cout << "Texture: "
              << texture.getSize().x << "x"
              << texture.getSize().y << '\n';

    std::cout << "Renderer: "
              << renderer.getSize().x << "x"
              << renderer.getSize().y << '\n';

    initialized = true;

    previousFrame = std::chrono::steady_clock::now();

    Fl::add_timeout(
        1.0 / 60.0,
        timerCallback,
        this
    );

    return true;
}

void SFMLView::draw()
{
    if (!childWindow || !IsWindow(childWindow))
        return;

    // Synchronize the native child HWND with the FLTK widget.
    SetWindowPos(
        childWindow,
        nullptr,
        x(),
        y(),
        std::max(1, w()),
        std::max(1, h()),
        SWP_NOZORDER |
        SWP_NOACTIVATE |
        SWP_SHOWWINDOW
    );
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

    const sf::FloatRect bounds = sprite.getGlobalBounds();

    const float maxX = std::max(
        0.f,
        static_cast<float>(renderer.getSize().x)
            - bounds.size.x
    );

    const float maxY = std::max(
        0.f,
        static_cast<float>(renderer.getSize().y)
            - bounds.size.y
    );

    sf::Vector2f position = sprite.getPosition();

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
        std::cerr << "OpenGL context activation failed\n";
        return;
    }

    update(deltaTime);

    // Distinctive background to verify rendering.
    renderer.clear(sf::Color::Red);

    renderer.draw(sprite);

    renderer.display();	
}

void SFMLView::setKey(int key, bool pressed)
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

void SFMLView::setFocused(bool value)
{
    focused = value;

    if (!focused)
        clearKeys();
}

void SFMLView::clearKeys()
{
    left = false;
    right = false;
    up = false;
    down = false;
}

void SFMLView::resize(int x, int y, int w, int h)
{
    Fl_Widget::resize(x, y, w, h);

    if (!childWindow || !IsWindow(childWindow))
        return;

    SetWindowPos(
        childWindow,
        nullptr,
        x,
        y,
        std::max(1, w),
        std::max(1, h),
        SWP_NOZORDER |
        SWP_NOACTIVATE
    );

    // Keep SFML's cached rendering dimensions synchronized.
    if (renderer.isOpen())
    {
        renderer.setSize({
            static_cast<unsigned>(std::max(1, w)),
            static_cast<unsigned>(std::max(1, h))
        });
    }
}
