#include "Live2DView.hpp"
#include <cmath>

Live2DView::Live2DView()
    : panel_({430.f, 600.f}), hair_({160.f, 90.f}),
      head_(76.f), body_(112.f), eyeL_(6.f), eyeR_(6.f) {
    panel_.setPosition({470.f, 0.f});
    panel_.setFillColor(sf::Color(28, 31, 43));
    body_.setOrigin({112.f,112.f}); body_.setScale({0.72f,1.45f});
    body_.setPosition({685.f,430.f}); body_.setFillColor(sf::Color(105,125,190));
    head_.setOrigin({76.f,76.f}); head_.setPosition({685.f,230.f});
    head_.setFillColor(sf::Color(244,203,181));
    hair_.setOrigin({80.f,70.f}); hair_.setPosition({685.f,177.f});
    hair_.setFillColor(sf::Color(75,55,95));
    eyeL_.setPosition({650.f,222.f}); eyeR_.setPosition({706.f,222.f});
    eyeL_.setFillColor(sf::Color(45,45,60)); eyeR_.setFillColor(sf::Color(45,45,60));
}
void Live2DView::update(float dt) {
    elapsed_ += dt;
    const float bob = 3.f * std::sin(elapsed_ * 1.8f);
    head_.setPosition({685.f,230.f+bob});
    body_.setPosition({685.f,430.f+bob});
    hair_.setPosition({685.f,177.f+bob});
}
void Live2DView::draw(sf::RenderTarget& target) {
    target.draw(panel_); target.draw(body_); target.draw(head_);
    target.draw(hair_); target.draw(eyeL_); target.draw(eyeR_);
}
