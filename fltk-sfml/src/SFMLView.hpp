#pragma once

#include <FL/Fl_Widget.H>

#include <SFML/Graphics.hpp>

#include <chrono>
#include <memory>
#include <vector>

class SFMLView : public Fl_Widget
{
public:
    SFMLView(int x, int y, int w, int h);
    ~SFMLView() override;

    // Initializes the off-screen SFML renderer and loads the sprite.
    bool initialize();

    void draw() override;
    int handle(int event) override;
    void resize(int x, int y, int w, int h) override;

    void setKey(int key, bool pressed);
    void setFocused(bool focused);
    void clearKeys();

private:
    std::unique_ptr<sf::RenderTexture> renderer;
    sf::Texture texture;
    sf::Sprite sprite;

    // FLTK displays an RGB copy of the SFML render texture.
    std::vector<unsigned char> rgbPixels;
    int frameWidth = 0;
    int frameHeight = 0;

    bool initialized = false;
    bool focused = false;
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;

    float speed = 250.f;
    std::chrono::steady_clock::time_point previousFrame{};

    static void timerCallback(void* userdata);

    bool createRenderTarget(int width, int height);
    void update(float deltaTime);
    void render();
    void copyFrameToRgb();
};
