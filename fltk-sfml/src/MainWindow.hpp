
#pragma once

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>

#include "SFMLView.hpp"

class MainWindow : public Fl_Double_Window
{
public:
    MainWindow(int w, int h, const char* title);

    ~MainWindow() override;

    bool initialize();

    int handle(int event) override;

    void resize(int x, int y, int w, int h) override;

private:
    Fl_Menu_Bar* menu = nullptr;
    SFMLView* view = nullptr;

    static MainWindow* activeWindow;

    static int globalEventHandler(int event);

    static void quitCallback(Fl_Widget*, void* userdata);

    static void aboutCallback(Fl_Widget*, void* userdata);
};
