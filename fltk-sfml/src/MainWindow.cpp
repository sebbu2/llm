
#include "MainWindow.hpp"

#include <FL/Fl.H>
#include <FL/fl_ask.H>

MainWindow::MainWindow(int w, int h, const char* title)
    : Fl_Double_Window(w, h, title)
{
    begin();

    menu = new Fl_Menu_Bar(0, 0, w, 25);

    // File menu
    menu->add(
        "&File/Quit",
        FL_ALT + 'q',
        quitCallback,
        this
    );

    // Help menu
    menu->add(
        "&Help/About",
        0,
        aboutCallback,
        this
    );

    // Embedded SFML rendering surface
    view = new SFMLView(
        0,
        25,
        w,
        h - 25
    );

    end();

    // Allow the rendering surface to receive keyboard focus.
    resizable(view);

    // Make menu shortcuts available regardless of focused widget.
    menu->global();
}

void MainWindow::initialize()
{
    // The native window must exist before SFML can attach to it.
    show();

    view->initialize();

    view->take_focus();
}

void MainWindow::resize(int x, int y, int w, int h)
{
    Fl_Double_Window::resize(x, y, w, h);

    if (menu)
        menu->resize(0, 0, w, 25);

    if (view)
        view->resize(0, 25, w, h - 25);
}

void MainWindow::quitCallback(Fl_Widget*, void*)
{
    Fl::delete_widget(Fl::first_window());
}

void MainWindow::aboutCallback(Fl_Widget*, void*)
{
    fl_message(
        "FLTK + SFML\n\n"
        "An embedded SFML rendering application."
    );
}

