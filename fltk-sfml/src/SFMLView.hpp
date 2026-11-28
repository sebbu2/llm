
#pragma once

#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/Enumerations.H>

#include <SFML/Graphics.hpp>

class SFMLView : public Fl_Window
{
public:
    SFMLView(int x, int y, int w, int h);

    ~SFMLView() override;

    void initialize();

    int handle(int event) override;

    void resize(int x, int y, int w, int h) override;

    void render();

private:
    sf::RenderWindow renderer;

    sf::Texture texture;
    sf::Sprite sprite;

    bool initialized = false;
    bool focused = false;

    float speed = 250.f;

    bool keyLeft = false;
    bool keyRight = false;
    bool keyUp = false;
    bool keyDown = false;

    static void timerCallback(void* userdata);

    void update(float deltaTime);

    void setKeyState(int key, bool pressed);
};

