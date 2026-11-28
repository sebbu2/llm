#pragma once
#include <SFML/Graphics.hpp>

// Animated SFML stand-in. Replace with CubismRenderer_OpenGL after installing
// the separately licensed Cubism Native SDK.
class Live2DView {
public:
    Live2DView();
    void update(float dt);
    void draw(sf::RenderTarget& target);
private:
    sf::RectangleShape panel_, hair_;
    sf::CircleShape head_, body_, eyeL_, eyeR_;
    float elapsed_{0.f};
};
