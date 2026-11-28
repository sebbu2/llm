
#include <FL/Fl.H>

#include "MainWindow.hpp"

int main()
{
    MainWindow window(
        900,
        650,
        "FLTK 1.4.5 + SFML 3.1.0"
    );

    if (!window.initialize())
        return 1;

    return Fl::run();
}

