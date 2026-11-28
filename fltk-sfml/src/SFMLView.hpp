
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <FL/Fl_Widget.H>

#include <SFML/Graphics.hpp>

#include <windows.h>

#include <chrono>

class SFMLView : public Fl_Widget
{
public:
    SFMLView(int x, int y, int w, int h);

    ~SFMLView() override;

    bool initialize(HWND parent);

	void draw() override;

    void resize(int x, int y, int w, int h) override;

    void setKey(int key, bool pressed);

    void setFocused(bool focused);

    void clearKeys();

private:
    HWND childWindow = nullptr;

    sf::RenderWindow renderer;

    sf::Texture texture;
    sf::Sprite sprite;

    bool initialized = false;
    bool focused = false;

    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;

    float speed = 250.f;

    std::chrono::steady_clock::time_point previousFrame;

    static constexpr wchar_t WindowClassName[] =
        L"FLTK_SFML_RenderSurface";

    static ATOM registerWindowClass();

    static LRESULT CALLBACK windowProc(
        HWND hwnd,
        UINT message,
        WPARAM wParam,
        LPARAM lParam
    );

    static void timerCallback(void* userdata);

    void render();

    void update(float deltaTime);
};
