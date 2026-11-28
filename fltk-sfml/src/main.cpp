
#include <FL/Fl.H>

#include "MainWindow.hpp"

int main(int argc, char** argv)
{
    MainWindow window(
        900,
        650,
        "FLTK + SFML"
    );

    window.initialize();

    return Fl::run();
}

