#include <FL/Fl.H>
#include <CubismFramework.hpp>

#include "MainWindow.hpp"

#include <iostream>

int main(int argc, char** argv)
{
    (void)argc;
    (void)argv;

    // High-DPI awareness (optional, FLTK 1.4)
    Fl::use_high_res_GL(1);

    auto* window = new MainWindow(1100, 700, "Live2D / Spine Viewer");
    if (!window->initialize()) {
        std::cerr << "Failed to initialize main window\n";
        delete window;
        return 1;
    }

    const int result = Fl::run();

    // Clean up Cubism after all windows are gone
    Csm::CubismFramework::Dispose();

    return result;
}
