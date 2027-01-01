#include "connecting_view.h"

ConnectingView::ConnectingView(Sprite *renderOn)
{
    sprite = renderOn;
}

void ConnectingView::render()
{
    sprite->fillScreen(0);
    sprite->setTextColor(Color::COLOR_WHITE);
    sprite->setFont(&fonts::Roboto18);
    sprite->setTextSize(1);
    sprite->drawCenterString("Connecting...", 
                             LCD_H_RES / 2, 
                             LCD_V_RES / 2 - 8 // optically center
                             );
}
