#include <stdlib.h>
// E-paper
#include "EPD_2in13_V3.h"
#include "GUI_Paint.h"
#include "Debug.h"
#include "DisplayLayout.h"

#define FONT Font16
#define TEXT_X 0
#define TEXT_Y 0

unsigned char* imageBuffer;


void PicoCH_InitialiseDisplay()
{
    EPD_2in13_V3_Init();
    EPD_2in13_V3_Clear();

    int imageSize = ((EPD_2in13_V3_WIDTH % 8 == 0) ? (EPD_2in13_V3_WIDTH / 8) : (EPD_2in13_V3_WIDTH / 8 + 1)) * EPD_2in13_V3_HEIGHT;
    imageBuffer = (unsigned char*)malloc(imageSize);
        
    Paint_NewImage(imageBuffer, EPD_2in13_V3_WIDTH, EPD_2in13_V3_HEIGHT, 90, WHITE);
    Paint_Clear(WHITE);
    DEV_Delay_ms(100);

    Paint_SelectImage(imageBuffer);
    EPD_2in13_V3_Display(imageBuffer);
}

void PicoCH_DirectWriteToDisplay(unsigned char* contents)
{
    // Take the entire buffer and write it to the screen. Every row is
    // always fully space-padded to DISPLAY_COLS by the renderers (see
    // HomeScreen.c/DiagnosticScreen.c's WriteRow) - there's no embedded
    // null to scan for within a row, so this just slices fixed-width
    // chunks straight across.
    int row, col;
    unsigned char* p;

    Paint_Clear(WHITE);

    p = contents;
    for (row = 0; row < DISPLAY_ROWS; ++row)
    {
        unsigned char rowContents[DISPLAY_COLS + 1];
        for (col = 0; col < DISPLAY_COLS; ++col)
        {
            rowContents[col] = *p;
            ++p;
        }
        rowContents[DISPLAY_COLS] = 0;

        Paint_DrawString_EN(TEXT_X, TEXT_Y + row * FONT.Height, rowContents, &FONT, WHITE, BLACK);
    }
    EPD_2in13_V3_Display_Partial(imageBuffer);
}
