
#include "MainWindow.hpp"

#include <FL/Fl.H>
#include <FL/fl_ask.H>

MainWindow::MainWindow(int w, int h, const char* title)
    : Fl_Double_Window(w, h, title)
{
    begin();

    menu = new Fl_Menu_Bar(0, 0, w, 25);

    // Alt+F opens the File menu through its mnemonic.
    menu->add(
        "&File/Quit",
        FL_CTRL + 'q',
        quitCallback,
        this
    );

    menu->add(
        "&Help/About",
        0,
        aboutCallback,
        this
    );

    // Make menu shortcuts available regardless of focused widget.
    menu->global();

    view = new SFMLView(0, 25, w, h - 25);

    end();

    resizable(view);

    size_range(400, 300);
}

bool MainWindow::initialize()
{
    // The native FLTK window must exist first.
    show();

	// Ensure the native child windows have been created.
    wait_for_expose();
    Fl::flush();

    if (!view->initialize())
    {
        hide();
        return false;
    }

    view->take_focus();

    return true;
}

void MainWindow::resize(int x, int y, int w, int h)
{
    Fl_Double_Window::resize(x, y, w, h);

    if (menu)
        menu->resize(0, 0, w, 25);

    if (view)
        view->resize(0, 25, w, h - 25);
}

void MainWindow::quitCallback(
    Fl_Widget*,
    void* userdata
)
{
    auto* window = static_cast<MainWindow*>(userdata);

    window->hide();
}

void MainWindow::aboutCallback(
    Fl_Widget*,
    void*
)
{
    fl_message(
        "FLTK 1.4.5 + SFML 3.1.0\n\n"
        "Embedded SFML rendering inside FLTK."
    );
}

int MainWindow::handle(int event)
{
    if (event == FL_SHORTCUT)
    {
        const int key = Fl::event_key();
        const int state = Fl::event_state();

        if ((state & FL_ALT) &&
            (key == 'f' || key == 'F'))
        {
            menu->play_menu(menu->menu());

            return 1;
        }
    }

    return Fl_Double_Window::handle(event);
}
