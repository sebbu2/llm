
#include "MainWindow.hpp"

#include <FL/Fl.H>
#include <FL/fl_ask.H>
#include <FL/platform.H>

#include <iostream>

MainWindow* MainWindow::activeWindow = nullptr;

MainWindow::MainWindow(
    int w,
    int h,
    const char* title
)
    : Fl_Double_Window(w, h, title)
{
    begin();

    menu = new Fl_Menu_Bar(0, 0, w, 25);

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

    // Make Ctrl+Q work independently of keyboard focus.
    menu->global();

    view = new SFMLView(
        0,
        25,
        w,
        h - 25
    );

    end();

    resizable(view);

    size_range(400, 300);

    activeWindow = this;

    Fl::add_handler(globalEventHandler);
}

MainWindow::~MainWindow()
{
    Fl::remove_handler(globalEventHandler);

    if (activeWindow == this)
        activeWindow = nullptr;
}

bool MainWindow::initialize()
{
    // Create the native FLTK top-level window first.
    show();

    wait_for_expose();
    Fl::flush();

    HWND parent = fl_win32_xid(this);

    if (!parent || !IsWindow(parent))
    {
        std::cerr << "Could not obtain main FLTK HWND\n";
        return false;
    }

    if (!view->initialize(parent))
    {
        std::cerr << "SFMLView initialization failed\n";
        return false;
    }

    view->setFocused(true);

    return true;
}

int MainWindow::globalEventHandler(int event)
{
    if (!activeWindow || !activeWindow->menu)
        return 0;

    if (event == FL_SHORTCUT || event == FL_KEYDOWN)
    {
        const int key = Fl::event_key();
        const int state = Fl::event_state();

        if ((state & FL_ALT) &&
            (key == 'f' || key == 'F'))
        {
            // The first root-level menu item is File.
            activeWindow->menu->play_menu(
                activeWindow->menu->menu()
            );

            return 1;
        }
    }

    return 0;
}

int MainWindow::handle(int event)
{
    switch (event)
    {
        case FL_FOCUS:
            view->setFocused(true);
            break;

        case FL_UNFOCUS:
            view->setFocused(false);
            break;

        case FL_KEYDOWN:
        case FL_SHORTCUT:
        {
            const int key = Fl::event_key();

            switch (key)
            {
                case FL_Left:
                case FL_Right:
                case FL_Up:
                case FL_Down:
                    view->setKey(key, true);
                    return 1;

                default:
                    break;
            }

            break;
        }

        case FL_KEYUP:
        {
            const int key = Fl::event_key();

            switch (key)
            {
                case FL_Left:
                case FL_Right:
                case FL_Up:
                case FL_Down:
                    view->setKey(key, false);
                    return 1;

                default:
                    break;
            }

            break;
        }

        default:
            break;
    }

    return Fl_Double_Window::handle(event);
}

void MainWindow::resize(
    int x,
    int y,
    int w,
    int h
)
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
        "Win32 embedded rendering example."
    );
}
