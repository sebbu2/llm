
#pragma once

#include <FL/Fl.H>
#include <FL/Fl_Window.H>

#include <SFML/Graphics.hpp>

#include <chrono>

class SFMLView : public Fl_Window
{
public:
    SFMLView(int x, int y, int w, int h);
    ~SFMLView() override;

    bool initialize();

    int handle(int event) override;

    void resize(int x, int y, int w, int h) override;

private:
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

    static void timerCallback(void* userdata);

    void render();
    void update(float deltaTime);
    void setKeyState(int key, bool pressed);
    void clearKeys();
};

