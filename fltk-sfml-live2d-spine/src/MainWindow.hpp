#pragma once

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>

#include "SFMLView.hpp"

#include <vector>

class MainWindow : public Fl_Double_Window
{
public:
    MainWindow(int w, int h, const char* title);
    ~MainWindow() override;

    bool initialize();
    int handle(int event) override;
    void resize(int x, int y, int w, int h) override;

    // Factory used by the "New Window" menu entry
    static void createNewWindow();

private:
    Fl_Menu_Bar* menu = nullptr;
    SFMLView* view = nullptr;

    // Keep track of all open windows so we can clean up / focus correctly
    static std::vector<MainWindow*> windows;
    static MainWindow* focusedWindow;

    static int globalEventHandler(int event);

    // Menu callbacks
    static void quitCallback(Fl_Widget*, void* userdata);
    static void aboutCallback(Fl_Widget*, void* userdata);
    static void switchModelCallback(Fl_Widget*, void* userdata);
    static void newWindowCallback(Fl_Widget*, void* userdata);
    static void showLive2DCallback(Fl_Widget*, void* userdata);
    static void showSpineCallback(Fl_Widget*, void* userdata);
};
