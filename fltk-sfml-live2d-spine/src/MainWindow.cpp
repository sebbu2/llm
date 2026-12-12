#include "MainWindow.hpp"

#include <FL/Fl.H>
#include <FL/fl_ask.H>

#include <algorithm>
#include <iostream>

std::vector<MainWindow*> MainWindow::windows;
MainWindow* MainWindow::focusedWindow = nullptr;

MainWindow::MainWindow(int w, int h, const char* title)
    : Fl_Double_Window(w, h, title)
{
    begin();

    menu = new Fl_Menu_Bar(0, 0, w, 25);
    menu->add("&File/New Window",   FL_CTRL + 'n', newWindowCallback, this);
    menu->add("&File/Quit",         FL_CTRL + 'q', quitCallback, this);
    menu->add("&View/Switch Model", FL_Tab,        switchModelCallback, this);
    menu->add("&View/Live2D",       0,             showLive2DCallback, this);
    menu->add("&View/Spine",        0,             showSpineCallback, this);
    menu->add("&Help/About",        0,             aboutCallback, this);
    menu->global();

    view = new SFMLView(0, 25, w, h - 25);

    end();
    resizable(view);
    size_range(640, 480);

    windows.push_back(this);
    focusedWindow = this;

    // Global handler only needs to be registered once
    static bool handlerAdded = false;
    if (!handlerAdded) {
        Fl::add_handler(globalEventHandler);
        handlerAdded = true;
    }
}

MainWindow::~MainWindow()
{
    auto it = std::find(windows.begin(), windows.end(), this);
    if (it != windows.end())
        windows.erase(it);

    if (focusedWindow == this)
        focusedWindow = windows.empty() ? nullptr : windows.back();
}

bool MainWindow::initialize()
{
    show();
    Fl::wait(0.05);
    Fl::flush();

    if (!view->initialize()) {
    fl_alert("SFML view initialization failed.\nSee the console for details.");
		return false;
	}

	view->redraw();
	redraw();
	view->take_focus();
	return true;
}

int MainWindow::globalEventHandler(int event)
{
    if (event == FL_SHORTCUT || event == FL_KEYDOWN) {
        const int key   = Fl::event_key();
        const int state = Fl::event_state();

        // Alt+F opens the File menu (common convenience)
        if ((state & FL_ALT) && (key == 'f' || key == 'F')) {
            if (focusedWindow && focusedWindow->menu) {
                const Fl_Menu_Item* items = focusedWindow->menu->menu();
                if (items)
                    focusedWindow->menu->play_menu(items);
                return 1;
            }
        }
    }
    return 0;
}

int MainWindow::handle(int event)
{
    switch (event) {
        case FL_FOCUS:
            focusedWindow = this;
            if (view) view->setFocused(true);
            break;
        case FL_UNFOCUS:
            if (view) view->setFocused(false);
            break;
        default:
            break;
    }
    return Fl_Double_Window::handle(event);
}

void MainWindow::resize(int x, int y, int w, int h)
{
    Fl_Double_Window::resize(x, y, w, h);
    if (menu) menu->resize(0, 0, w, 25);
    if (view) view->resize(0, 25, w, h - 25);
}

// ---------------------------------------------------------------------------
// Menu callbacks
// ---------------------------------------------------------------------------

void MainWindow::quitCallback(Fl_Widget*, void* userdata)
{
    auto* window = static_cast<MainWindow*>(userdata);
    window->hide();

    // If this was the last window, leave the FLTK loop
    if (windows.size() <= 1)
        Fl::awake(); // helps the main loop notice the last window is gone
}

void MainWindow::aboutCallback(Fl_Widget*, void*)
{
    fl_message(
        "FLTK + SFML + Live2D + Spine\n\n"
        "Tab or View menu to switch models.\n"
        "File / New Window creates additional windows.\n"
        "Ctrl+Q or File / Quit closes the current window."
    );
}

void MainWindow::switchModelCallback(Fl_Widget*, void* userdata)
{
    auto* window = static_cast<MainWindow*>(userdata);
    if (window && window->view)
        window->view->switchModel();
}

void MainWindow::showLive2DCallback(Fl_Widget*, void* userdata)
{
    auto* window = static_cast<MainWindow*>(userdata);
    if (window && window->view)
        window->view->setModelType(ModelType::Live2D);
}

void MainWindow::showSpineCallback(Fl_Widget*, void* userdata)
{
    auto* window = static_cast<MainWindow*>(userdata);
    if (window && window->view)
        window->view->setModelType(ModelType::Spine);
}

void MainWindow::newWindowCallback(Fl_Widget*, void*)
{
    createNewWindow();
}

void MainWindow::createNewWindow()
{
    // Slight offset so multiple windows are visible
    static int offset = 40;
    auto* win = new MainWindow(1100, 700, "Live2D / Spine Viewer");
    win->position(100 + offset, 80 + offset);
    offset = (offset + 30) % 200;

    if (!win->initialize()) {
        delete win;
        fl_alert("Failed to create new window.");
        return;
    }
}
