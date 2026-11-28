#include "Live2DView.hpp"
#include <SFML/Graphics.hpp>
#include <algorithm>
#include <cmath>
#include <optional>

int main() {
    sf::ContextSettings settings;
    settings.antialiasingLevel = 4;
    settings.majorVersion = 3; settings.minorVersion = 3;
    sf::RenderWindow window(sf::VideoMode({900u,600u}), "SFML + Live2D Cubism",
        sf::Style::Default, sf::State::Windowed, settings);
    window.setVerticalSyncEnabled(true);

    sf::Texture texture;
    const bool loaded = texture.loadFromFile("assets/player.png");
    sf::Sprite sprite(texture);
    if (loaded) {
        const auto b = sprite.getLocalBounds();
        const float scale = 64.f / std::max(b.size.x,b.size.y);
        sprite.setScale({scale,scale}); sprite.setOrigin(b.size/2.f);
    }
    sf::RectangleShape fallback({54.f,54.f});
    fallback.setOrigin({27.f,27.f}); fallback.setFillColor(sf::Color(90,190,130));
    sf::Vector2f pos{220.f,300.f};
    constexpr float speed = 260.f;
    Live2DView live2d;
    sf::Clock clock;

    while (window.isOpen()) {
        const float dt = std::min(clock.restart().asSeconds(),0.05f);
        while (const std::optional event = window.pollEvent()) {
            if (event->is<sf::Event::Closed>()) window.close();
            if (const auto* e = event->getIf<sf::Event::Resized>()) {
                sf::Vector2f s(static_cast<float>(e->size.x),static_cast<float>(e->size.y));
                window.setView(sf::View(sf::FloatRect({0.f,0.f},s)));
            }
        }
        sf::Vector2f d{};
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Left)) d.x -= 1.f;
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Right)) d.x += 1.f;
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Up)) d.y -= 1.f;
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Down)) d.y += 1.f;
        if (d.x != 0.f || d.y != 0.f) {
            const float n = std::sqrt(d.x*d.x+d.y*d.y);
            d /= n; pos += d*speed*dt;
        }
        const auto size = window.getSize();
        const float left = static_cast<float>(size.x)*0.52f;
        pos.x = std::clamp(pos.x,28.f,std::max(28.f,left-28.f));
        pos.y = std::clamp(pos.y,28.f,std::max(28.f,static_cast<float>(size.y)-28.f));

        live2d.update(dt);
        window.clear(sf::Color(18,20,29));
        sf::RectangleShape leftPanel({left,static_cast<float>(size.y)});
        leftPanel.setFillColor(sf::Color(35,39,52)); window.draw(leftPanel);
        if (loaded) { sprite.setPosition(pos); window.draw(sprite); }
        else { fallback.setPosition(pos); window.draw(fallback); }
        live2d.draw(window);
        window.display();
    }
}
