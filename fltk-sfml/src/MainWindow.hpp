
#pragma once

#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>

#include "SFMLView.hpp"

class MainWindow : public Fl_Double_Window
{
public:
    MainWindow(int w, int h, const char* title);

    bool initialize();

    void resize(int x, int y, int w, int h) override;
	int handle(int event) override;

private:
    Fl_Menu_Bar* menu = nullptr;
    SFMLView* view = nullptr;

    static void quitCallback(Fl_Widget*, void* userdata);
    static void aboutCallback(Fl_Widget*, void* userdata);
};

