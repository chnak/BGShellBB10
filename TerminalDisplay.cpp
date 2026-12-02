/*
    This file is part of Konsole, a terminal emulator for KDE.
    
    Copyright (C) 2006-7 by Robert Knight <robertknight@gmail.com>
    Copyright (C) 1997,1998 by Lars Doelle <lars.doelle@on-line.de>
    
    Rewritten for QT4 by e_k <e_k at users.sourceforge.net>, Copyright (C)2008

    Ported to Blackberry Playbook by BGmot <support@tm-k.com>, 2012

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA
    02110-1301  USA.
*/

// Own
#include "TerminalDisplay.h"
#include "bgshelldirs.h"
#include "diag.h"
#include "emoji_atlas.h"

// Hold timings for the copy/paste gesture. The line lights up first, so the
// finger gets an answer straight away; the menu then opens by itself instead
// of waiting for the finger to lift, because nobody can guess how long "long"
// is supposed to be. 700 + 600 ms in total - three seconds feels broken on a
// terminal where every other tap answers at once.
static const int kHoldLineMs = 700;
static const int kHoldMenuMs = 600;
#include "cshell.h"      // CShellSession::send() - per-tab input path
#include "cmdpanel.h"

// Qt
#include <QtGui/QApplication>
#include <QtGui/QBoxLayout>
#include <QtGui/QClipboard>
#include <QtGui/QKeyEvent>
#include <QtCore/QEvent>
#include <QtCore/QTime>
#include <QtCore/QVector>
#include <QtCore/QFile>
#include <QtCore/QDir>
#include <QtCore/QTextStream>
#include <QtCore/QDateTime>
#include <QtCore/QSettings>
#include <QtGui/QMessageBox>
#include <QtCore/QFile>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>

// Rendering diagnostic: updateImage() ran but no paint followed. If a frozen
// screen is ever reported again, data/render.log shows whether the output
// reached the widget at all. Capped, so a long session cannot fill the disk.
static void rlog(const char* what, int a = 0, int b = 0)
{
  static int n = 0;
  if (n > 200)
    return;
  ++n;
  QFile f(bgshellDataPath(QString::fromLatin1("data/render.log")));
  if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
    return;
  QTextStream ts(&f);
  ts << QTime::currentTime().toString("HH:mm:ss.zzz") << ' '
     << QString::fromLatin1(what) << " a=" << a << " b=" << b << '\n';
}

// How much the shell produced, and when it was last measured.  A full
// screen program (claude) can send thousands of bytes per second; when the
// app cannot keep up with that, the UI thread stalls and the platform kills
// the app.  The rate is written to the diag log every two seconds.
static qint64 gOutBytes = 0;
static qint64 gOutLogMs = 0;

// From main.cpp: "OpenSSH_x.y" of the client that PATH resolves to, or
// 0.0 when the probe failed (keeps us on the conservative option set).
extern int gSshMajor;
extern int gSshMinor;
#include <QtGui/QGridLayout>
#include <QtGui/QPlainTextEdit>
#include <QtGui/QPushButton>
#include <QtGui/QDialog>
#include <QtGui/QVBoxLayout>
#include <QtGui/QLabel>
#include <QtGui/QLayout>
#include <QtGui/QPainter>
#include <QtGui/QPixmap>
#include <QtGui/QScrollBar>
#include <QtGui/QMenu>
#include <QtGui/QTouchEvent>
#include <QtCore/QLineF>
#include <QtGui/QStyle>
#include <QtCore>
#include <QtGui>
#include <fcntl.h>
#include <stdlib.h>   // calloc for the IME engine

#ifdef __QNXNTO__
#include <sys/keycodes.h>   // KEYCODE_LEFT_SHIFT / KEYCODE_RIGHT_SHIFT
#endif

#include "Filter.h"
#include "konsole_wcwidth.h"
#include "ScreenWindow.h"
#include "Screen.h"          // isAlternateScreen() for the scroll fallback
#include "TerminalCharacterDecoder.h"
#include "ColorTables.h"

#include "mymainwindow.h"
#include "symbolpanel.h"
#include "imepanel.h"
#include "keybar.h"
#include "mydevicetype.h"
#include "uitheme.h"
extern int gActiveFd;
extern bool bCtrlFlag;
extern bool bShiftFlag;
extern CMyMainWindow *mainWindow;
extern uDeviceType dtDevice;
extern QString gTerminalFontFamily;

using namespace Konsole;

#ifndef loc
#define loc(X,Y) ((Y)*_columns+(X))
#endif

#define yMouseScroll 1

#define REPCHAR   "ABCDEFGHIJKLMNOPQRSTUVWXYZ" \
                  "abcdefgjijklmnopqrstuvwxyz" \
                  "0123456789./+@"

// scroll increment used when dragging selection at top/bottom of window.

// static
bool TerminalDisplay::_antialiasText = true;
bool TerminalDisplay::HAVE_TRANSPARENCY = false;

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Colors                                     */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/* Note that we use ANSI color order (bgr), while IBMPC color order is (rgb)

   Code        0       1       2       3       4       5       6       7
   ----------- ------- ------- ------- ------- ------- ------- ------- -------
   ANSI  (bgr) Black   Red     Green   Yellow  Blue    Magenta Cyan    White
   IBMPC (rgb) Black   Blue    Green   Cyan    Red     Magenta Yellow  White
*/


ScreenWindow* TerminalDisplay::screenWindow() const
{
    return _screenWindow;
}
void TerminalDisplay::setScreenWindow(ScreenWindow* window)
{
    // disconnect existing screen window if any
    if ( _screenWindow )
    {
        disconnect( _screenWindow , 0 , this , 0 );
    }

    _screenWindow = window;

    if ( window )
    {
//#warning "The order here is not specified - does it matter whether updateImage or updateLineProperties comes first?"
        connect( _screenWindow , SIGNAL(outputChanged()) , this , SLOT(updateLineProperties()) );
        connect( _screenWindow , SIGNAL(outputChanged()) , this , SLOT(updateImage()) );
	window->setWindowLines(_lines);
    }
}

const ColorEntry* TerminalDisplay::colorTable() const
{
  return _colorTable;
}

void TerminalDisplay::setColorTable(const ColorEntry table[])
{
  for (int i = 0; i < TABLE_COLORS; i++)
      _colorTable[i] = table[i];

  QPalette p = palette();
  p.setColor( backgroundRole(), _colorTable[DEFAULT_BACK_COLOR].color );
  setPalette( p );

  // Avoid propagating the palette change to the scroll bar 
  _scrollBar->setPalette( QApplication::palette() );  

  update();
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                   Font                                    */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/*
   The VT100 has 32 special graphical characters. The usual vt100 extended
   xterm fonts have these at 0x00..0x1f.

   QT's iso mapping leaves 0x00..0x7f without any changes. But the graphicals
   come in here as proper unicode characters.

   We treat non-iso10646 fonts as VT100 extended and do the requiered mapping
   from unicode to 0x00..0x1f. The remaining translation is then left to the
   QCodec.
*/

static inline bool isLineChar(quint16 c) { return ((c & 0xFF80) == 0x2500);}
static inline bool isLineCharString(const QString& string)
{
		return (string.length() > 0) && (isLineChar(string.at(0).unicode()));
}
						

// assert for i in [0..31] : vt100extended(vt100_graphics[i]) == i.

unsigned short Konsole::vt100_graphics[32] =
{ // 0/8     1/9    2/10    3/11    4/12    5/13    6/14    7/15
  0x0020, 0x25C6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0,
  0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c,
  0xF800, 0xF801, 0x2500, 0xF803, 0xF804, 0x251c, 0x2524, 0x2534,
  0x252c, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00b7
};

void TerminalDisplay::fontChange(const QFont&)
{
  QFontMetrics fm(font());
  // The row has to be at least as tall as ascent+descent.  QPainter draws a
  // cell with drawText(rect, ...), which clips to that rectangle, and a
  // glyph that reaches below the baseline ('_' is almost entirely there)
  // is silently cut off when the row is only nFontSize tall.
  {
    const int want = mainWindow->nFontSize + _lineSpacing + 2;
    const int need = fm.ascent() + fm.descent() + _lineSpacing;
    _fontHeight = qMax(want, need);
  }

  // waba TerminalDisplay 1.123:
  // "Base character width on widest ASCII character. This prevents too wide
  //  characters in the presence of double wide (e.g. Japanese) characters."
  // Get the width from representative normal width characters
  _fontWidth = qRound((double)fm.width(REPCHAR)/(double)strlen(REPCHAR));
  _fixedFont = true;

  int fw = fm.width(REPCHAR[0]);
  for(unsigned int i=1; i< strlen(REPCHAR); i++)
  {
     if (fw != fm.width(REPCHAR[i]))
    {
      _fixedFont = false;
      break;
    }
  }

  if (_fontWidth < 1)
    _fontWidth=1;

  _fontAscent = fm.ascent();

  emit changedFontMetricSignal( _fontHeight, _fontWidth );
  propagateSize();
  update();
}

void TerminalDisplay::setVTFont(const QFont& f)
{
  QFont font = f;

  QFontMetrics metrics(font);

  //if ( metrics.height() < height() && metrics.maxWidth() < width() )
  if ( metrics.height()-1 < height() && metrics.maxWidth() < width() )
  {
    // hint that text should be drawn without anti-aliasing.  
    // depending on the user's font configuration, this may not be respected
    if (!_antialiasText)
        font.setStyleStrategy( QFont::NoAntialias );
 
    // experimental optimization.  Konsole assumes that the terminal is using a 
    // mono-spaced font, in which case kerning information should have an effect.
    // Disabling kerning saves some computation when rendering text. 
    font.setKerning(false);

    QWidget::setFont(font);
    fontChange(font);
  }
}

void TerminalDisplay::setFont(const QFont &)
{
  // ignore font change request if not coming from konsole itself
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                         Constructor / Destructor                          */
/*                                                                           */
/* ------------------------------------------------------------------------- */

TerminalDisplay::TerminalDisplay(QWidget *parent)
:QWidget(parent)
,_screenWindow(0)
,_allowBell(true)
,_gridLayout(0)
,_fontHeight(1)
,_fontWidth(1)
,_fontAscent(1)
,_lines(1)
,_columns(1)
,_usedLines(1)
,_usedColumns(1)
,_contentHeight(1)
,_contentWidth(1)
,_image(0)
,_snapshot(0)
,_snapshotValid(false)
,_randomSeed(0)
,_resizing(false)
,_terminalSizeHint(false)
,_terminalSizeStartup(true)
,_bidiEnabled(false)
,_actSel(0)
,_wordSelectionMode(false)
,_lineSelectionMode(false)
,_preserveLineBreaks(false)
,_columnSelectionMode(false)
,_scrollbarLocation(NoScrollBar)
,_wordCharacters(":@-./_~")
,_bellMode(SystemBeepBell)
,_blinking(false)
,_cursorBlinking(false)
,_hasBlinkingCursor(false)
,_needsFullRepaint(false)
,_imgUpdates(0)
,_paintedUpdate(0)
,_refreshTimer(0)
,_watchdogTries(0)
,_inPaint(false)
,_forceCount(0)
,_lastIdleProbeMs(0)
,_lastTickMs(0)
,_ctrlDrag(false)
,_tripleClickMode(SelectWholeLine)
,_isFixedSize(false)
,_possibleTripleClick(false)
,_resizeWidget(0)
,_resizeTimer(0)
,_flowControlWarningEnabled(false)
,_outputSuspendedLabel(0)
,_lineSpacing(0)
,_colorsInverted(false)
,_blendColor(qRgba(0,0,0,0xff))
,_filterChain(new TerminalImageFilterChain())
,_cursorShape(BlockCursor)
,_metaArmed(false)
,_ctrlHeld(false)
,_lastShiftNative(0)
,_lastShiftScan(0)
,_lastShiftWasRight(false)
,_metaBadge(0)
,_symPanel(0)
,_imeOn(false)
,_imeCommitMs(0)
,_ime(0)
,_imePanel(0)
,_bottomReserve(0)
,_suppressSizeHint(false)
,_imeBadge(0)
,_keyBar(0)
,_keyBarOn(false)

,_cmdPanel(0)

,_sshPwdTimer(0)
,_sshPwdTries(0)
,_lastSshPort(22)
,_dcShown(false)
,_sshDiagShown(false)
,_dcBanner(0)
,_dcLabel(0)
,_tsLongTimer(0)
,_tsMode(0)
,_tsMoved(false)
,_tsLongFired(false)
,_tsPinchBase(0)
,_tsPinchPx(0)
,_tsPinchCur(0)
,_tsTwoMode(0)
,_tsBaseY(0)
,_tsLastY(0)
,_tsScrollAcc(0)
,_tsTouching(false)
,_tsScrolling(false)
,_tsDragLastY(0)
,_tsLastTapMs(0)
,_tsLongStage(0)
,_tsMenuShown(false)
,_inputSession(0)
{
  // terminal applications are not designed with Right-To-Left in mind,
  // so the layout is forced to Left-To-Right
  setLayoutDirection(Qt::LeftToRight);

  // The offsets are not yet calculated.
  // Do not calculate these too often to be more smoothly when resizing
  // konsole in opaque mode.
  _topMargin = DEFAULT_TOP_MARGIN;
  _leftMargin = DEFAULT_LEFT_MARGIN;

  // create scroll bar for scrolling output up and down
  // set the scroll bar's slider to occupy the whole area of the scroll bar initially
  _scrollBar = new QScrollBar(this);
  setScroll(0,0); 
  _scrollBar->setCursor( Qt::ArrowCursor );
  connect(_scrollBar, SIGNAL(valueChanged(int)), this, 
  					  SLOT(scrollBarPositionChanged(int)));

  // setup timers for blinking cursor and text
  _blinkTimer   = new QTimer(this);
  connect(_blinkTimer, SIGNAL(timeout()), this, SLOT(blinkEvent()));
  _blinkCursorTimer   = new QTimer(this);
  connect(_blinkCursorTimer, SIGNAL(timeout()), this, SLOT(blinkCursorEvent()));

  // Watchdog for the case where output reached the character grid but never
  // reached the screen. It does nothing while the two counters agree, so an
  // idle terminal pays one timer tick every 400 ms and nothing else, and a
  // stalled one heals within half a second instead of waiting for a touch.
  _refreshTimer = new QTimer(this);
  _refreshTimer->setInterval(400);
  connect(_refreshTimer, SIGNAL(timeout()), this, SLOT(refreshWatchdog()));
  _refreshTimer->start();

//  QCursor::setAutoHideCursor( this, true );
  
  setUsesMouse(false);
  // Take finger input ourselves: a tap focuses, a long press selects the line
  // and offers copy/paste, two fingers pinch-zoom or scroll the scrollback.
  setAttribute(Qt::WA_AcceptTouchEvents, true);
  setColorTable(whiteonblack_color_table); 
//  setColorTable(blackonlightyellow_color_table); 
  setMouseTracking(true);

  // Enable drag and drop 
  setAcceptDrops(true); // attempt
  dragInfo.state = diNone;

  setFocusPolicy( Qt::WheelFocus );

  // enable input method support
  setAttribute(Qt::WA_InputMethodEnabled, true);

  // this is an important optimization, it tells Qt
  // that TerminalDisplay will handle repainting its entire area.
  setAttribute(Qt::WA_OpaquePaintEvent);

  _gridLayout = new QGridLayout(this);
  _gridLayout->setMargin(0);

  setLayout( _gridLayout ); 

  //set up a warning message when the user presses Ctrl+S to avoid confusion
  connect( this,SIGNAL(flowControlKeyPressed(bool)),this,SLOT(outputSuspended(bool)) );

  {
    QSettings settings;
    // Reading KeyBarOn is all this constructor may do.  It used to write
    // "ImeOn=false" here on every construction - i.e. once per tab - and a
    // QSettings write is a file write: opening five tabs meant five disk hits
    // before a single character appeared, and the key was never read back
    // anyway (nothing in the app reads ImeOn).  The IME now starts off simply
    // because _imeOn is initialised to false.
    if (settings.value(QString("KeyBarOn"), false).toBool())
      setKeyBarEnabled(true);
  }

}

TerminalDisplay::~TerminalDisplay()
{
  qApp->removeEventFilter( this );
  
  delete[] _image;
  delete[] _snapshot;

  delete _gridLayout;
  delete _outputSuspendedLabel;
  delete _filterChain;
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                             Display Operations                            */
/*                                                                           */
/* ------------------------------------------------------------------------- */

/**
 A table for emulating the simple (single width) unicode drawing chars.
 It represents the 250x - 257x glyphs. If it's zero, we can't use it.
 if it's not, it's encoded as follows: imagine a 5x5 grid where the points are numbered
 0 to 24 left to top, top to bottom. Each point is represented by the corresponding bit.

 Then, the pixels basically have the following interpretation:
 _|||_
 -...-
 -...-
 -...-
 _|||_

where _ = none
      | = vertical line.
      - = horizontal line.
 */


enum LineEncode
{
    TopL  = (1<<1),
    TopC  = (1<<2),
    TopR  = (1<<3),

    LeftT = (1<<5),
    Int11 = (1<<6),
    Int12 = (1<<7),
    Int13 = (1<<8),
    RightT = (1<<9),

    LeftC = (1<<10),
    Int21 = (1<<11),
    Int22 = (1<<12),
    Int23 = (1<<13),
    RightC = (1<<14),

    LeftB = (1<<15),
    Int31 = (1<<16),
    Int32 = (1<<17),
    Int33 = (1<<18),
    RightB = (1<<19),

    BotL  = (1<<21),
    BotC  = (1<<22),
    BotR  = (1<<23)
};

#include "LineFont.h"

static void drawLineChar(QPainter& paint, int x, int y, int w, int h, uchar code)
{
    //Calculate cell midpoints, end points.
    int cx = x + w/2;
    int cy = y + h/2;
    int ex = x + w - 1;
    int ey = y + h - 1;

    quint32 toDraw = LineChars[code];

    //Top _lines:
    if (toDraw & TopL)
        paint.drawLine(cx-1, y, cx-1, cy-2);
    if (toDraw & TopC)
        paint.drawLine(cx, y, cx, cy-2);
    if (toDraw & TopR)
        paint.drawLine(cx+1, y, cx+1, cy-2);

    //Bot _lines:
    if (toDraw & BotL)
        paint.drawLine(cx-1, cy+2, cx-1, ey);
    if (toDraw & BotC)
        paint.drawLine(cx, cy+2, cx, ey);
    if (toDraw & BotR)
        paint.drawLine(cx+1, cy+2, cx+1, ey);

    //Left _lines:
    if (toDraw & LeftT)
        paint.drawLine(x, cy-1, cx-2, cy-1);
    if (toDraw & LeftC)
        paint.drawLine(x, cy, cx-2, cy);
    if (toDraw & LeftB)
        paint.drawLine(x, cy+1, cx-2, cy+1);

    //Right _lines:
    if (toDraw & RightT)
        paint.drawLine(cx+2, cy-1, ex, cy-1);
    if (toDraw & RightC)
        paint.drawLine(cx+2, cy, ex, cy);
    if (toDraw & RightB)
        paint.drawLine(cx+2, cy+1, ex, cy+1);

    //Intersection points.
    if (toDraw & Int11)
        paint.drawPoint(cx-1, cy-1);
    if (toDraw & Int12)
        paint.drawPoint(cx, cy-1);
    if (toDraw & Int13)
        paint.drawPoint(cx+1, cy-1);

    if (toDraw & Int21)
        paint.drawPoint(cx-1, cy);
    if (toDraw & Int22)
        paint.drawPoint(cx, cy);
    if (toDraw & Int23)
        paint.drawPoint(cx+1, cy);

    if (toDraw & Int31)
        paint.drawPoint(cx-1, cy+1);
    if (toDraw & Int32)
        paint.drawPoint(cx, cy+1);
    if (toDraw & Int33)
        paint.drawPoint(cx+1, cy+1);

}

void TerminalDisplay::drawLineCharString(	QPainter& painter, int x, int y, const QString& str, 
									const Character* attributes)
{
		const QPen& currentPen = painter.pen();
		
		if ( attributes->rendition & RE_BOLD )
		{
			QPen boldPen(currentPen);
			boldPen.setWidth(3);
			painter.setPen( boldPen );
		}	
//+++_fontWidth=15;//+++
		for (int i=0 ; i < str.length(); i++)
		{
			uchar code = str[i].cell();
        	if (LineChars[code])
            	drawLineChar(painter, x + (_fontWidth*i), y, _fontWidth, _fontHeight, code);
		}

		painter.setPen( currentPen );
}

void TerminalDisplay::setKeyboardCursorShape(KeyboardCursorShape shape)
{
    _cursorShape = shape;
}
TerminalDisplay::KeyboardCursorShape TerminalDisplay::keyboardCursorShape() const
{
    return _cursorShape;
}
void TerminalDisplay::setKeyboardCursorColor(bool useForegroundColor, const QColor& color)
{
    if (useForegroundColor)
        _cursorColor = QColor(); // an invalid color means that
                                 // the foreground color of the
                                 // current character should
                                 // be used

    else
        _cursorColor = color;
}
QColor TerminalDisplay::keyboardCursorColor() const
{
    return _cursorColor;
}

void TerminalDisplay::setOpacity(qreal opacity)
{
    QColor color(_blendColor);
    color.setAlphaF(opacity);

    // enable automatic background filling to prevent the display
    // flickering if there is no transparency
    if ( color.alpha() == 255 ) 
    {
        setAutoFillBackground(true);
    }
    else
    {
        setAutoFillBackground(false);
    }

    _blendColor = color.rgba();
}

void TerminalDisplay::drawBackground(QPainter& painter, const QRect& rect, const QColor& backgroundColor, bool useOpacitySetting )
{
        // the area of the widget showing the contents of the terminal display is drawn
        // using the background color from the color scheme set with setColorTable()
        //
        // the area of the widget behind the scroll-bar is drawn using the background
        // brush from the scroll-bar's palette, to give the effect of the scroll-bar
        // being outside of the terminal display and visual consistency with other KDE
        // applications.  
        //
        QRect scrollBarArea = _scrollBar->isVisible() ? 
                                    rect.intersected(_scrollBar->geometry()) :
                                    QRect();
        QRegion contentsRegion = QRegion(rect).subtracted(scrollBarArea);
        QRect contentsRect = contentsRegion.boundingRect();

        if ( HAVE_TRANSPARENCY && qAlpha(_blendColor) < 0xff && useOpacitySetting ) 
        {
            QColor color(backgroundColor);
            color.setAlpha(qAlpha(_blendColor));

            painter.save();
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.fillRect(contentsRect, color);
            painter.restore();
        } 
        else {
	    painter.fillRect(contentsRect, backgroundColor);
	}

        painter.fillRect(scrollBarArea,_scrollBar->palette().background());
}

void TerminalDisplay::drawCursor(QPainter& painter, 
                                 const QRect& rect,
                                 const QColor& foregroundColor,
                                 const QColor& /*backgroundColor*/,
                                 bool& invertCharacterColor)
{
    QRect cursorRect = rect;
    cursorRect.setHeight(_fontHeight - _lineSpacing - 1);
    
    if (!_cursorBlinking)
    {
       if ( _cursorColor.isValid() )
           painter.setPen(_cursorColor);
       else {
    	    painter.setPen(foregroundColor);
	}

       if ( _cursorShape == BlockCursor )
       {
            // draw the cursor outline, adjusting the area so that
            // it is draw entirely inside 'rect'
            int penWidth = qMax(1,painter.pen().width());

            painter.drawRect(cursorRect.adjusted(penWidth/2,
                                                 penWidth/2,
                                                 - penWidth/2 - penWidth%2,
                                                 - penWidth/2 - penWidth%2));
            if ( hasFocus() )
            {
                painter.fillRect(cursorRect, _cursorColor.isValid() ? _cursorColor : foregroundColor);
	    
                if ( !_cursorColor.isValid() )
                {
                    // invert the colour used to draw the text to ensure that the character at
                    // the cursor position is readable
                    invertCharacterColor = true;
                }
            }
       }
       else if ( _cursorShape == UnderlineCursor )
            painter.drawLine(cursorRect.left(),
                             cursorRect.bottom(),
                             cursorRect.right(),
                             cursorRect.bottom());
       else if ( _cursorShape == IBeamCursor )
            painter.drawLine(cursorRect.left(),
                             cursorRect.top(),
                             cursorRect.left(),
                             cursorRect.bottom());
    
    }
}

void TerminalDisplay::drawCharacters(QPainter& painter,
                                     const QRect& rect,
                                     const QString& text,
                                     const Character* style,
                                     bool invertCharacterColor)
{
    // don't draw text which is currently blinking
    if ( _blinking && (style->rendition & RE_BLINK) )
            return;
   
    // setup bold and underline
    bool useBold = style->rendition & RE_BOLD || style->isBold(_colorTable) || font().bold();
    bool useUnderline = style->rendition & RE_UNDERLINE || font().underline();

    QFont font = painter.font();
    if (    font.bold() != useBold 
         || font.underline() != useUnderline )
    {
       font.setBold(useBold);
       font.setUnderline(useUnderline);
       painter.setFont(font);
    }

    const CharacterColor& textColor = ( invertCharacterColor ? style->backgroundColor : style->foregroundColor );
    const QColor color = textColor.color(_colorTable);

    QPen pen = painter.pen();
    if ( pen.color() != color )
    {
        pen.setColor(color);
        painter.setPen(color);
    }
    // draw text
    if ( isLineCharString(text) ) {
	  	drawLineCharString(painter,rect.x(),rect.y(),text,style);
    }
    else
	{
		// the drawText(rect,flags,string) overload is used here with null flags
		// instead of drawText(rect,string) because the (rect,string) overload causes 
		// the application's default layout direction to be used instead of 
		// the widget-specific layout direction, which should always be
		// Qt::LeftToRight for this widget
        painter.drawText(rect,0,text);
	}
}

void TerminalDisplay::drawTextFragment(QPainter& painter , 
                                       const QRect& rect,
                                       const QString& text, 
                                       const Character* style)
{
    painter.save();

    // setup painter 
    const QColor foregroundColor = style->foregroundColor.color(_colorTable);
    const QColor backgroundColor = style->backgroundColor.color(_colorTable);
    
    // draw background if different from the display's background color
    if ( backgroundColor != palette().background().color() )
        drawBackground(painter,rect,backgroundColor, false /* do not use transparency */);

    // draw cursor shape if the current character is the cursor
    // this may alter the foreground and background colors
    bool invertCharacterColor = false;
    if ( style->rendition & RE_CURSOR ){
        drawCursor(painter,rect,foregroundColor,backgroundColor,invertCharacterColor);
    }
    // draw text
    drawCharacters(painter,rect,text,style,invertCharacterColor);

    painter.restore();
}

// Colour emoji are not glyphs: Qt 4 cannot rasterise a colour font and the
// FreeType in the BB10 NDK is too old for COLR/CPAL/CBDT as well.  The emoji
// are therefore blitted out of an atlas that was rendered on the host (see
// tools/make-emoji-atlas.py).
//
// The painter is put back into device coordinates first.  The surrounding
// code scales the painter for double width and double height lines, and a
// stretched emoji would look wrong; the cell is placed with the same
// arithmetic the text of that cell would have used.
void TerminalDisplay::drawEmojiFragment(QPainter& painter,
                                        int gridX, int gridY, int columns,
                                        int atlasIndex, const Character* style)
{
    const QImage& atlas = EmojiAtlas::atlasImage();
    if (atlas.isNull())
        return;

    const QRect source = EmojiAtlas::cellRect(atlasIndex);
    if (!source.isValid())
        return;

    int scaleX = 1;
    int scaleY = 1;
    if (gridY < (int)_lineProperties.size()) {
        if (_lineProperties[gridY] & LINE_DOUBLEWIDTH)
            scaleX = 2;
        if (_lineProperties[gridY] & LINE_DOUBLEHEIGHT)
            scaleY = 2;
    }

    const int cellWidth = _fontWidth * columns * scaleX;
    const int cellHeight = _fontHeight * scaleY;

    // The same positions the text of that cell would have been drawn at, see
    // drawContents() for the derivation.
    const int left = textOriginX() + _fontWidth * gridX
                     - (scaleX == 2 ? _fontWidth * columns / 2 : 0);
    const int top = contentsRect().topLeft().y() + _topMargin + _fontHeight * gridY
                    + _fontHeight / 2 - scaleY * _fontHeight / 2;

    painter.save();
    painter.resetMatrix();

    const QRect cell(left, top, cellWidth, cellHeight);

    const QColor foregroundColor = style->foregroundColor.color(_colorTable);
    const QColor backgroundColor = style->backgroundColor.color(_colorTable);

    // draw background if different from the display's background color
    if (backgroundColor != palette().background().color())
        drawBackground(painter, cell, backgroundColor, false /* do not use transparency */);

    // draw cursor shape if the current character is the cursor
    bool invertCharacterColor = false;
    const bool cursorHere = (style->rendition & RE_CURSOR) != 0;
    if (cursorHere)
        drawCursor(painter, cell, foregroundColor, backgroundColor, invertCharacterColor);

    // Keep the emoji square and centred in the cell.
    const int side = qMin(cell.width(), cell.height());
    const QRect target(cell.left() + (cell.width() - side) / 2,
                       cell.top() + (cell.height() - side) / 2,
                       side, side);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(target, atlas, source);

    // A filled block cursor would be hidden completely under the emoji, so
    // its outline is drawn once more on top of it.
    if (cursorHere && !_cursorBlinking && hasFocus() && _cursorShape == BlockCursor)
    {
        QRect cursorRect = cell;
        cursorRect.setHeight(_fontHeight - _lineSpacing - 1);
        const int penWidth = qMax(1, painter.pen().width());
        painter.drawRect(cursorRect.adjusted(penWidth / 2,
                                             penWidth / 2,
                                             - penWidth / 2 - penWidth % 2,
                                             - penWidth / 2 - penWidth % 2));
    }

    painter.restore();
}

void TerminalDisplay::setRandomSeed(uint randomSeed) { _randomSeed = randomSeed; }
uint TerminalDisplay::randomSeed() const { return _randomSeed; }

#if 0
/*!
    Set XIM Position
*/
void TerminalDisplay::setCursorPos(const int curx, const int cury)
{
    QPoint tL  = contentsRect().topLeft();
    int    tLx = tL.x();
    int    tLy = tL.y();

    int xpos, ypos;
    ypos = _topMargin + tLy + _fontHeight*(cury-1) + _fontAscent;
    xpos = _leftMargin + tLx + _fontWidth*curx;
    //setMicroFocusHint(xpos, ypos, 0, _fontHeight); //### ???
    // fprintf(stderr, "x/y = %d/%d\txpos/ypos = %d/%d\n", curx, cury, xpos, ypos);
    _cursorLine = cury;
    _cursorCol = curx;
}
#endif

// scrolls the image by 'lines', down if lines > 0 or up otherwise.
//
// the terminal emulation keeps track of the scrolling of the character 
// image as it receives input, and when the view is updated, it calls scrollImage() 
// with the final scroll amount.  this improves performance because scrolling the 
// display is much cheaper than re-rendering all the text for the 
// part of the image which has moved up or down.  
// Instead only new lines have to be drawn
//
// note:  it is important that the area of the display which is 
// scrolled aligns properly with the character grid - 
// which has a top left point at (_leftMargin,_topMargin) , 
// a cell width of _fontWidth and a cell height of _fontHeight).    
void TerminalDisplay::scrollImage(int lines , const QRect& screenWindowRegion)
{
	// if the flow control warning is enabled this will interfere with the 
	// scrolling optimisations and cause artifacts.  the simple solution here
	// is to just disable the optimisation whilst it is visible
	if ( _outputSuspendedLabel && _outputSuspendedLabel->isVisible() ) {
		return;
	}

    // constrain the region to the display
    // the bottom of the region is capped to the number of lines in the display's
    // internal image - 2, so that the height of 'region' is strictly less
    // than the height of the internal image.
    QRect region = screenWindowRegion;
    region.setBottom( qMin(region.bottom(),this->_lines-2) ); 

    if (    lines == 0 
         || _image == 0
         || !region.isValid() 
         || (region.top() + abs(lines)) >= region.bottom() 
         || this->_lines <= region.height() ) return;

    QRect scrollRect;

    void* firstCharPos = &_image[ region.top() * this->_columns ];
    void* lastCharPos = &_image[ (region.top() + abs(lines)) * this->_columns ];

    int top = _topMargin + (region.top() * _fontHeight);
    int linesToMove = region.height() - abs(lines);
    int bytesToMove = linesToMove * 
                      this->_columns *
                      sizeof(Character);

    Q_ASSERT( linesToMove > 0 );
    Q_ASSERT( bytesToMove > 0 );

    //scroll internal image
    if ( lines > 0 )
    {
        // check that the memory areas that we are going to move are valid
        Q_ASSERT( (char*)lastCharPos + bytesToMove < 
                  (char*)(_image + (this->_lines * this->_columns)) );
        
        Q_ASSERT( (lines*this->_columns) < _imageSize ); 

        //scroll internal image down
        memmove( firstCharPos , lastCharPos , bytesToMove ); 

        // Keep the paint reference in step with the data, otherwise the row
        // comparison in paintEvent() would report every scrolled row as
        // changed and repaint the whole screen on each scroll step.
        if (_snapshot)
            memmove( _snapshot + region.top() * this->_columns ,
                     _snapshot + (region.top() + abs(lines)) * this->_columns ,
                     bytesToMove );
      
        //set region of display to scroll, making sure that
        //the region aligns correctly to the character grid 
        scrollRect = QRect( textOriginX() , top, 
                            this->_usedColumns * _fontWidth , 
                            linesToMove * _fontHeight );
    }
    else
    {
        // check that the memory areas that we are going to move are valid
        Q_ASSERT( (char*)firstCharPos + bytesToMove < 
                  (char*)(_image + (this->_lines * this->_columns)) );

        //scroll internal image up
        memmove( lastCharPos , firstCharPos , bytesToMove ); 

        if (_snapshot)
            memmove( _snapshot + (region.top() + abs(lines)) * this->_columns ,
                     _snapshot + region.top() * this->_columns ,
                     bytesToMove );
     
        //set region of the display to scroll, making sure that
        //the region aligns correctly to the character grid
        QPoint topPoint( textOriginX() , top + abs(lines)*_fontHeight );

        scrollRect = QRect( topPoint ,
                     QSize( this->_usedColumns*_fontWidth , 
                            linesToMove * _fontHeight ));
    }

    //scroll the display vertically to match internal _image
    scroll( 0 , _fontHeight * (-lines) , scrollRect );
}

QRegion TerminalDisplay::hotSpotRegion() const 
{
	QRegion region;
	foreach( Filter::HotSpot* hotSpot , _filterChain->hotSpots() )
	{
		QRect rect;
		rect.setLeft(hotSpot->startColumn());
		rect.setTop(hotSpot->startLine());
		rect.setRight(hotSpot->endColumn());
		rect.setBottom(hotSpot->endLine());

		region |= imageToWidget(rect); 
	}
	return region;
}

void TerminalDisplay::processFilters() 
{
	if (!_screenWindow)
		return;

	QRegion preUpdateHotSpots = hotSpotRegion();

	// use _screenWindow->getImage() here rather than _image because
	// other classes may call processFilters() when this display's
	// ScreenWindow emits a scrolled() signal - which will happen before
	// updateImage() is called on the display and therefore _image is 
	// out of date at this point
	_filterChain->setImage( _screenWindow->getImage(),
							_screenWindow->windowLines(),
							_screenWindow->windowColumns(),
							_screenWindow->getLineProperties() );
    _filterChain->process();

	QRegion postUpdateHotSpots = hotSpotRegion();

	update( preUpdateHotSpots | postUpdateHotSpots );
}

void TerminalDisplay::updateImage() 
{
  if ( !_screenWindow )
      return;

  // A hidden tab still receives output, and the character grid has to keep
  // up with it.  An older version skipped the whole update here and only
  // remembered "stale": the rows were then copied whenever something else
  // forced a repaint - so a widget the platform briefly reported as not
  // visible (or a tab that came back) showed an old frame until the user
  // touched or scrolled it.  That looked like a frozen terminal in full
  // full screen apps such as claude.  Comparing characters is cheap; the
  // paint is what costs, and update() is already a no-op for a widget that is
  // really hidden, so the repaint request below is not conditional.

  // optimization - scroll the existing image where possible and 
  // avoid expensive text drawing for parts of the image that 
  // can simply be moved up or down
  scrollImage( _screenWindow->scrollCount() ,
               _screenWindow->scrollRegion() );
  _screenWindow->resetScrollCount();

  Character* const newimg = _screenWindow->getImage();
  int lines = _screenWindow->windowLines();
  int columns = _screenWindow->windowColumns();

  setScroll( _screenWindow->currentLine() , _screenWindow->lineCount() );

  if (!_image)
     updateImageSize(); // Create _image

  Q_ASSERT( this->_usedLines <= this->_lines );
  Q_ASSERT( this->_usedColumns <= this->_columns );

  int y,x,len;

  // Rows holding blinking text: blinkEvent() repaints only these, instead of
  // the whole widget twice a second.
  _blinkLines.clear();

  QPoint tL  = contentsRect().topLeft();

  int    tLx = textOriginX();
  int    tLy = tL.y();
  _hasBlinker = false;

  CharacterColor cf;       // undefined
  CharacterColor _clipboard;       // undefined
  int cr  = -1;   // undefined

  const int linesToUpdate = qMin(this->_lines, qMax(0,lines  ));
  const int columnsToUpdate = qMin(this->_columns,qMax(0,columns));

  QChar *disstrU = new QChar[columnsToUpdate];
  char *dirtyMask = new char[columnsToUpdate+2]; 
  QRegion dirtyRegion;

  // debugging variable, this records the number of lines that are found to
  // be 'dirty' ( ie. have changed from the old _image to the new _image ) and
  // which therefore need to be repainted
  int dirtyLineCount = 0;

  for (y = 0; y < linesToUpdate; y++)
  {
    const Character*       currentLine = &_image[y*this->_columns];
    const Character* const newLine = &newimg[y*columns];

    bool updateLine = false;

    // Remember the rows that blink so the blink timer can stay cheap.
    {
      bool lineBlinks = false;
      for (x = 0; x < columnsToUpdate; ++x)
      {
        if (newLine[x].rendition & RE_BLINK)
        {
          lineBlinks = true;
          break;
        }
      }
      if (lineBlinks)
      {
        _hasBlinker = true;
        _blinkLines.append(y);
      }
    }
    
    // The dirty mask indicates which characters need repainting. We also
    // mark surrounding neighbours dirty, in case the character exceeds
    // its cell boundaries
    memset(dirtyMask, 0, columnsToUpdate+2);
   
    for( x = 0 ; x < columnsToUpdate ; x++)
    {
        if ( newLine[x] != currentLine[x] ) 
        {
            dirtyMask[x] = true;
        }
    }

    if (!_resizing) // not while _resizing, we're expecting a paintEvent
    for (x = 0; x < columnsToUpdate; x++)
    {
      _hasBlinker |= (newLine[x].rendition & RE_BLINK);
    
      // Start drawing if this character or the next one differs.
      // We also take the next one into account to handle the situation
      // where characters exceed their cell width.
      if (dirtyMask[x])
      {
        quint16 c = newLine[x+0].character;
        if ( !c )
            continue;
        int p = 0;
        disstrU[p++] = c; //fontMap(c);
        bool lineDraw = isLineChar(c);
        bool doubleWidth = (x+1 == columnsToUpdate) ? false : (newLine[x+1].character == 0);
        cr = newLine[x].rendition;
        _clipboard = newLine[x].backgroundColor;
        if (newLine[x].foregroundColor != cf) cf = newLine[x].foregroundColor;
        int lln = columnsToUpdate - x;
        for (len = 1; len < lln; len++)
        {
            const Character& ch = newLine[x+len];

            if (!ch.character)
                continue; // Skip trailing part of multi-col chars.

			bool nextIsDoubleWidth = (x+len+1 == columnsToUpdate) ? false : (newLine[x+len+1].character == 0);

            if (  ch.foregroundColor != cf || 
                  ch.backgroundColor != _clipboard || 
                  ch.rendition != cr ||
                  !dirtyMask[x+len] || 
                  isLineChar(c) != lineDraw || 
                  nextIsDoubleWidth != doubleWidth )
            break;

          disstrU[p++] = c; //fontMap(c);
        }

        QString unistr(disstrU, p);

        bool saveFixedFont = _fixedFont;
        if (lineDraw)
           _fixedFont = false;
        if (doubleWidth)
           _fixedFont = false;

		updateLine = true;

		_fixedFont = saveFixedFont;
        x += len - 1;
      }
      
    }

	//both the top and bottom halves of double height _lines must always be redrawn
	//although both top and bottom halves contain the same characters, only 
    //the top one is actually 
	//drawn.
    if (_lineProperties.count() > y)
        updateLine |= (_lineProperties[y] & LINE_DOUBLEHEIGHT);

    // if the characters on the line are different in the old and the new _image
    // then this line must be repainted.    
    if (updateLine)
    {
        dirtyLineCount++;

        // add the area occupied by this line to the region which needs to be
        // repainted
        QRect dirtyRect = QRect( tLx , 
                                 _topMargin+tLy+_fontHeight*y , 
                                 _fontWidth * columnsToUpdate , 
                                 _fontHeight ); 	

        dirtyRegion |= dirtyRect;
    }

    // replace the line of characters in the old _image with the 
    // current line of the new _image 
    memcpy((void*)currentLine,(const void*)newLine,columnsToUpdate*sizeof(Character));
  }

  // if the new _image is smaller than the previous _image, then ensure that the area
  // outside the new _image is cleared 
  if ( linesToUpdate < _usedLines )
  {
    dirtyRegion |= QRect(   tLx , 
                            _topMargin+tLy+_fontHeight*linesToUpdate , 
                            _fontWidth * this->_columns , 
                            _fontHeight * (_usedLines-linesToUpdate) );
  }
  _usedLines = linesToUpdate;
  
  if ( columnsToUpdate < _usedColumns )
  {
    dirtyRegion |= QRect(   tLx+columnsToUpdate*_fontWidth , 
                            _topMargin+tLy , 
                            _fontWidth * (_usedColumns-columnsToUpdate) , 
                            _fontHeight * this->_lines );
  }
  _usedColumns = columnsToUpdate;

  dirtyRegion |= _inputMethodData.previousPreeditRect;

  // update the parts of the display which have changed. The request goes out
  // unconditionally, exactly as upstream Konsole does: update() does nothing
  // for a widget that is genuinely hidden, and making it conditional on
  // isVisible() is what left the screen frozen until the next touch.
  if (!isVisible())
    _needsFullRepaint = true;   // showEvent() repaints everything on return
  update(dirtyRegion);

  // Diagnostic only: 15 frames of dirty output with no paint in between means
  // the platform swallowed the repaint request.  The counter feeds the
  // watchdog timer, so it must only move when there really was something to
  // draw - a frame that changes nothing would otherwise look like a stall.
  if (dirtyLineCount > 0)
  {
    ++_imgUpdates;
    if ((_imgUpdates - _paintedUpdate) > 15)
      rlog("no-paint", _imgUpdates, _paintedUpdate);
  }

  if ( _hasBlinker && !_blinkTimer->isActive()) _blinkTimer->start( BLINK_DELAY ); 
  if (!_hasBlinker && _blinkTimer->isActive()) { _blinkTimer->stop(); _blinking = false; }
  delete[] dirtyMask;
  delete[] disstrU;

}

void TerminalDisplay::showResizeNotification()
{
  // Reserving room for the IME strip is our own doing, not a user resize:
  // flashing the "Size: 80 x 22" box on every 中文/EN switch is just noise.
  if (_suppressSizeHint)
     return;

  if (_terminalSizeHint && isVisible())
  {
     if (_terminalSizeStartup) {
       		_terminalSizeStartup=false;
       return;
     }
     if (!_resizeWidget)
     {
        _resizeWidget = new QLabel(("Size: XXX x XXX"), this);
        _resizeWidget->setMinimumWidth(_resizeWidget->fontMetrics().width(("Size: XXX x XXX")));
        _resizeWidget->setMinimumHeight(_resizeWidget->sizeHint().height());
		_resizeWidget->setAlignment(Qt::AlignCenter);

        _resizeWidget->setStyleSheet("background-color:palette(window);border-style:solid;border-width:1px;border-color:palette(dark)");

		_resizeTimer = new QTimer(this);
		_resizeTimer->setSingleShot(true);
        connect(_resizeTimer, SIGNAL(timeout()), _resizeWidget, SLOT(hide()));

     }
     QString sizeStr;
     sizeStr.sprintf("Size: %d x %d", _columns, _lines);
     _resizeWidget->setText(sizeStr);
     _resizeWidget->move((width()-_resizeWidget->width())/2,
                         (height()-_resizeWidget->height())/2+20);
     _resizeWidget->show();
     _resizeTimer->start(1000);
  }
}

void TerminalDisplay::setBlinkingCursor(bool blink)
{
  _hasBlinkingCursor=blink;
  
  if (blink && !_blinkCursorTimer->isActive()) 
      _blinkCursorTimer->start(BLINK_DELAY);
  
  if (!blink && _blinkCursorTimer->isActive()) 
  {
    _blinkCursorTimer->stop();
    if (_cursorBlinking)
      blinkCursorEvent();
    else
      _cursorBlinking = false;
  }
}

void TerminalDisplay::paintEvent( QPaintEvent* pe )
{
  _paintedUpdate = _imgUpdates;
  _watchdogTries = 0;
  _inPaint = true;
  QTime paintClock;
  paintClock.start();
  QPainter paint(this);

  if (!_image || !_snapshot || _usedColumns <= 0 || _usedLines <= 0)
  {
      paint.end();
      _inPaint = false;
      return;
  }

  const QRect cr = contentsRect();
  const QRect req = pe->region().boundingRect() & cr;
  const QRect textArea = textAreaRect();

  // What gets repainted is decided here, from the data, not from a remembered
  // "dirty" flag.  Every row is compared against the copy that produced the
  // pixels currently on screen: equal means those pixels are still correct,
  // different means the row is rebuilt *whole*, from column 0 to the last
  // column.  A row can never be missed and a row can never be half painted,
  // which are the two ways a ghost gets on screen.
  //
  // The whole widget is redrawn only when the pixels themselves cannot be
  // trusted: first paint, a resize, or a region covering most of the widget -
  // which is how an expose (after being covered or minimised) arrives.
  const qint64 crArea = qint64(cr.width()) * qint64(cr.height());
  const qint64 reqArea = qint64(req.width()) * qint64(req.height());
  const bool full = !_snapshotValid || reqArea * 2 > crArea;

  QVector<bool> dirty(_usedLines, false);
  int dirtyRows = 0;

  if (!full)
  {
      for (int y = 0; y < _usedLines; y++)
      {
          if (memcmp(&_image[y*_columns], &_snapshot[y*_columns],
                     _usedColumns * sizeof(Character)) != 0)
          {
              dirty[y] = true;
              ++dirtyRows;
          }
      }

      // Rows under the requested rectangle are repainted too: that area may
      // have just been uncovered, so its pixels are gone even though the
      // characters did not change.
      if (req.isValid() && !req.isEmpty() && req.bottom() >= textArea.top())
      {
          const int y0 = qBound(0, (req.top()    - textArea.top()) / _fontHeight, _usedLines-1);
          const int y1 = qBound(0, (req.bottom() - textArea.top()) / _fontHeight, _usedLines-1);
          for (int y = y0; y <= y1; y++)
          {
              if (!dirty[y]) { dirty[y] = true; ++dirtyRows; }
          }
      }

      if (dirtyRows == 0)
      {
          paint.end();
          _inPaint = false;
          return;
      }
  }

  if (full)
  {
      drawBackground(paint, cr, palette().background().color(),
                     true /* use opacity setting */);
      for (int y = 0; y < _usedLines; y++)
          drawContents(paint, rowRect(y));
      dirtyRows = _usedLines;
  }
  else
  {
      for (int y = 0; y < _usedLines; y++)
      {
          if (!dirty[y])
              continue;
          const QRect rr = rowRect(y);
          drawBackground(paint, rr, palette().background().color(),
                         true /* use opacity setting */);
          drawContents(paint, rr);
      }

      // Margins and the empty band below the last row belong to no row, so a
      // request touching them is cleared on its own.
      const QRegion outside = (pe->region() & cr) - QRegion(textArea);
      foreach (QRect r, outside.rects())
          drawBackground(paint, r, palette().background().color(), true);
  }

  // The pixels now agree with the grid; that grid is the reference for the
  // next comparison.
  memcpy(_snapshot, _image, _usedLines * _columns * sizeof(Character));
  _snapshotValid = true;
//    drawBackground(paint,contentsRect(),palette().background().color(),	true /* use opacity setting */);
//    drawContents(paint, contentsRect());    
  drawInputMethodPreeditString(paint,preeditRect());
  paintFilters(paint);

  paint.end();
  _inPaint = false;

  // Real cost of one full frame on this device, so the watchdog interval can
  // be chosen from measurements instead of guesses.
  const int paintMs = paintClock.elapsed();
  if (paintMs > 15)
      rlog("paint-ms", paintMs, 0);
  if (dirtyRows < _usedLines)
      rlog("rows", dirtyRows, paintMs);
}

QPoint TerminalDisplay::cursorPosition() const
{
	if (_screenWindow)
		return _screenWindow->cursorPosition();
	else
		return QPoint(0,0);
}

QRect TerminalDisplay::preeditRect() const
{
    const int preeditLength = string_width(_inputMethodData.preeditString);

    if ( preeditLength == 0 )
        return QRect();

    return QRect(textOriginX() + _fontWidth*cursorPosition().x(),
                 contentsRect().top() + _topMargin + _fontHeight*cursorPosition().y(),
                 _fontWidth*preeditLength,
                 _fontHeight);
}   

void TerminalDisplay::drawInputMethodPreeditString(QPainter& painter , const QRect& rect)
{
    if ( _inputMethodData.preeditString.isEmpty() ) {
        return;
    }
    const QPoint cursorPos = cursorPosition(); 

    bool invertColors = false;
    const QColor background = _colorTable[DEFAULT_BACK_COLOR].color;
    const QColor foreground = _colorTable[DEFAULT_FORE_COLOR].color;
    const Character* style = &_image[loc(cursorPos.x(),cursorPos.y())];

    drawBackground(painter,rect,background,true);
    drawCursor(painter,rect,foreground,background,invertColors);
    drawCharacters(painter,rect,_inputMethodData.preeditString,style,invertColors);

    _inputMethodData.previousPreeditRect = rect; 
}

FilterChain* TerminalDisplay::filterChain() const
{
    return _filterChain;
}

void TerminalDisplay::paintFilters(QPainter& painter)
{
//qDebug("%s %d paintFilters", __FILE__, __LINE__);

    // get color of character under mouse and use it to draw
    // lines for filters
    QPoint cursorPos = mapFromGlobal(QCursor::pos());
    int cursorLine;
    int cursorColumn;
    getCharacterPosition( cursorPos , cursorLine , cursorColumn );
    Character cursorCharacter = _image[loc(cursorColumn,cursorLine)];

    painter.setPen( QPen(cursorCharacter.foregroundColor.color(colorTable())) );

    // iterate over hotspots identified by the display's currently active filters 
    // and draw appropriate visuals to indicate the presence of the hotspot

    QList<Filter::HotSpot*> spots = _filterChain->hotSpots();
    QListIterator<Filter::HotSpot*> iter(spots);
    while (iter.hasNext())
    {
        Filter::HotSpot* spot = iter.next();

        for ( int line = spot->startLine() ; line <= spot->endLine() ; line++ )
        {
            int startColumn = 0;
            int endColumn = _columns-1; // TODO use number of _columns which are actually 
                                        // occupied on this line rather than the width of the 
                                        // display in _columns

            // ignore whitespace at the end of the lines
            while ( QChar(_image[loc(endColumn,line)].character).isSpace() && endColumn > 0 )
                endColumn--;
              
            // increment here because the column which we want to set 'endColumn' to
            // is the first whitespace character at the end of the line
            endColumn++;

            if ( line == spot->startLine() )
                startColumn = spot->startColumn();
            if ( line == spot->endLine() )
                endColumn = spot->endColumn();

            // subtract one pixel from
            // the right and bottom so that
            // we do not overdraw adjacent
            // hotspots
            //
            // subtracting one pixel from all sides also prevents an edge case where
            // moving the mouse outside a link could still leave it underlined 
            // because the check below for the position of the cursor
            // finds it on the border of the target area
            QRect r;
            r.setCoords( startColumn*_fontWidth + 1, line*_fontHeight + 1,
                             endColumn*_fontWidth - 1, (line+1)*_fontHeight - 1 ); 
                                                                           
            // Underline link hotspots 
            if ( spot->type() == Filter::HotSpot::Link )
            {
                QFontMetrics metrics(font());
        
                // find the baseline (which is the invisible line that the characters in the font sit on,
                // with some having tails dangling below)
                int baseline = r.bottom() - metrics.descent();
                // find the position of the underline below that
                int underlinePos = baseline + metrics.underlinePos();

                if ( r.contains( mapFromGlobal(QCursor::pos()) ) )
                    painter.drawLine( r.left() , underlinePos , 
                                      r.right() , underlinePos );
            }
            // Marker hotspots simply have a transparent rectanglular shape
            // drawn on top of them
            else if ( spot->type() == Filter::HotSpot::Marker )
            {
            //TODO - Do not use a hardcoded colour for this
                painter.fillRect(r,QBrush(QColor(255,0,0,120)));
            }
        }
    }
}
void TerminalDisplay::drawContents(QPainter &paint, const QRect &rect)
{
//qDebug("%s %d drawContents and rect x=%d y=%d w=%d h=%d", __FILE__, __LINE__, rect.x(), rect.y(),rect.width(),rect.height());

  const QPoint tL  = contentsRect().topLeft();
  const int    tLy = tL.y();

  // Same origin as updateImage(): drawContents() centres the text block, and
  // a dirty rect computed without that offset leaves a strip of the previous
  // frame along the right edge of every line.
  const int tLx = textOriginX();
  const int contentTop = tLy + _topMargin;

  if (_usedColumns <= 0 || _usedLines <= 0 || !_image)
      return;

  // Clip the damaged rect to the grid.  Clamping a rect that lies outside the
  // grid onto the last row (the old qMin/qMax pair did exactly that) painted
  // row N-1 into the empty area below the text - the duplicated lines users
  // reported as "overlapping text".  If the rect misses the grid, draw nothing.
  int lux = qMax(0, (rect.left()   - tLx       ) / _fontWidth);
  int luy = qMax(0, (rect.top()    - contentTop) / _fontHeight);
  int rlx = qMin(_usedColumns-1, (rect.right()  - tLx       ) / _fontWidth);
  int rly = qMin(_usedLines-1,   (rect.bottom() - contentTop) / _fontHeight);

  if (rlx < lux || rly < luy)
      return;

  const int bufferSize = _usedColumns;
  QChar *disstrU = new QChar[bufferSize];
  for (int y = luy; y <= rly; y++)
  {
    quint16 c = _image[loc(lux,y)].character;
    int x = lux;
    if(!c && x)
      x--; // Search for start of multi-column character
    for (; x <= rlx; x++)
    {
      int len = 1;
      int p = 0;

      // is this a single character or a sequence of characters ?
      if ( _image[loc(x,y)].rendition & RE_EXTENDED_CHAR )
      {
        // sequence of characters
        ushort extendedCharLength = 0;
        ushort* chars = ExtendedCharTable::instance
                            .lookupExtendedChar(_image[loc(x,y)].charSequence,extendedCharLength);
        for ( int index = 0 ; index < extendedCharLength ; index++ ) 
        {
            if ( p >= bufferSize )   // release builds have no Q_ASSERT: bound it for real
                break;
            disstrU[p++] = chars[index];
        }
      }
      else
      {
        // single character
        c = _image[loc(x,y)].character;
        if (c)
        {
             if ( p < bufferSize )
                 disstrU[p++] = c; //fontMap(c);
        }
      }

      bool lineDraw = isLineChar(c);
      bool doubleWidth = (_image[ qMin(loc(x,y)+1,_imageSize) ].character == 0);
      CharacterColor currentForeground = _image[loc(x,y)].foregroundColor;
      CharacterColor currentBackground = _image[loc(x,y)].backgroundColor;
      quint8 currentRendition = _image[loc(x,y)].rendition;
	  
      while (x+len <= rlx &&
             _image[loc(x+len,y)].foregroundColor == currentForeground &&
             _image[loc(x+len,y)].backgroundColor == currentBackground &&
             _image[loc(x+len,y)].rendition == currentRendition &&
             (_image[ qMin(loc(x+len,y)+1,_imageSize) ].character == 0) == doubleWidth &&
             isLineChar( c = _image[loc(x+len,y)].character) == lineDraw) // Assignment!
      {
        if (c && p < bufferSize)
          disstrU[p++] = c; //fontMap(c);
        if (doubleWidth) // assert((_image[loc(x+len,y)+1].character == 0)), see above if condition
          len++; // Skip trailing part of multi-column character
        len++;
      }
      if ((x+len < _usedColumns) && (!_image[loc(x+len,y)].character))
        len++; // Adjust for trailing part of multi-column character

	     bool save__fixedFont = _fixedFont;
         if (lineDraw)
            _fixedFont = false;
         if (doubleWidth)
            _fixedFont = false;
         QString unistr(disstrU,p);
		 
		 // A colour emoji is a private use character that stands in for the
		 // real one (see emoji_atlas.h).  It has no glyph, so it is blitted
		 // out of the atlas instead of being drawn as text.  The merge above
		 // always stops at a double width character, so an emoji is the one
		 // and only character of its fragment.
		 const bool isEmoji = (p == 1) && EmojiAtlas::isPlaceholder(unistr.at(0).unicode());

		 if (isEmoji)
		 {
			 drawEmojiFragment( paint,
					               x,
					               y,
					               len,
					               EmojiAtlas::indexFor(unistr.at(0).unicode()),
					               &_image[loc(x,y)] );
		 }
		 else
		 {
		 if (y < _lineProperties.size())
		 {
			if (_lineProperties[y] & LINE_DOUBLEWIDTH) {
				paint.scale(2,1);
			}
			
			if (_lineProperties[y] & LINE_DOUBLEHEIGHT) {
				paint.scale(1,2);
			}
		 }

		 //calculate the area in which the text will be drawn
		 QRect textArea = QRect( tLx+_fontWidth*x , 
				_topMargin+tLy+_fontHeight*y ,
				_fontWidth*len,
				_fontHeight);
		
		 //move the calculated area to take account of scaling applied to the painter.
		 //the position of the area from the origin (0,0) is scaled 
         //by the opposite of whatever
		 //transformation has been applied to the painter.  this ensures that 
		 //painting does actually start from textArea.topLeft() 
         //(instead of textArea.topLeft() * painter-scale)	
		 QMatrix inverted = paint.matrix().inverted();
//		 textArea.moveTopLeft( inverted.map(textArea.topLeft()) );
		 textArea.moveCenter( inverted.map(textArea.center()) );

		 
		 //paint text fragment
         drawTextFragment(	paint,
                		    textArea,
                		    unistr, 
					    	&_image[loc(x,y)] ); //, 
						    //0, 
						    //!_isPrinting );
		 }
         
		 _fixedFont = save__fixedFont;
     
		 //reset back to single-width, single-height _lines 
		 paint.resetMatrix();

		 if (y < _lineProperties.size()-1)
		 {
			//double-height _lines are represented by two adjacent _lines 
            //containing the same characters
			//both _lines will have the LINE_DOUBLEHEIGHT attribute.  
            //If the current line has the LINE_DOUBLEHEIGHT attribute, 
            //we can therefore skip the next line
			if (_lineProperties[y] & LINE_DOUBLEHEIGHT)
				y++;
		 }
		 
	    x += len - 1;
    }
  }
  delete [] disstrU;
}

void TerminalDisplay::blinkEvent()
{
  _blinking = !_blinking;

  // Deliberately no isVisible() gate: update() is already a no-op for a
  // widget that is genuinely hidden, and bailing out here is the same trap
  // that froze updateImage() - when the platform reports a visible widget as
  // hidden, the blink stops and the cursor sits frozen mid-cycle.

  if (_blinkLines.isEmpty() || !_image)
  {
      update();
      return;
  }

  QRegion region;
  const QRect cr = contentsRect();
  for (int i = 0; i < _blinkLines.size(); ++i)
  {
      const int y = _blinkLines.at(i);
      if (y < 0 || y >= _lines)
          continue;
      // Full width of the widget, not just the used columns: the text is
      // centred, so a narrow rect would leave the edges of the old frame.
      region |= QRect(cr.left(),
                      _topMargin + cr.top() + _fontHeight * y,
                      cr.width(),
                      _fontHeight);
  }
  update(region.isEmpty() ? QRegion(cr) : region);
}

// Runs every 400 ms and only does something when output reached the grid but
// the screen never followed. Two plain update() attempts first, then a
// synchronous repaint(): update() goes through the event queue and a queued
// request is exactly what a platform can drop, while repaint() paints now.
void TerminalDisplay::refreshWatchdog()
{
  const qint64 now = QDateTime::currentMSecsSinceEpoch();

  // How fast is the program talking to us?
  if (gOutLogMs == 0)
    gOutLogMs = now;
  else if ((now - gOutLogMs) > 2000)
  {
    bgshellDiag("out %lld bytes in %lld ms", (long long)gOutBytes,
                (long long)(now - gOutLogMs));
    gOutBytes = 0;
    gOutLogMs = now;
  }
  if (_lastTickMs > 0 && (now - _lastTickMs) > 1200)
    rlog("ui-stall", (int)(now - _lastTickMs), 0);  // the UI thread itself was blocked
  _lastTickMs = now;

  if (!_screenWindow || !_image || _usedColumns <= 0 || _usedLines <= 0)
    return;

  // Output reached the grid but the screen never followed: push it out.
  if (_imgUpdates > _paintedUpdate)
  {
      if (_watchdogTries >= 2)
      {
          rlog("force", _imgUpdates, _paintedUpdate);
          _watchdogTries = 0;
          forceRepaintNow();
          return;
      }
      rlog("watchdog-update", _imgUpdates, _paintedUpdate);
      ++_watchdogTries;
      update(contentsRect());
      return;
  }

  _watchdogTries = 0;

  // Idle: nothing is known to be dirty, so this is not about catching up - it
  // is a liveness probe for the paint channel itself.  A full repaint on every
  // tick would be visible while scrolling, so the probe runs once every 2 s:
  // cheap enough to leave on permanently, frequent enough to catch a dropped
  // paint before the screen stays stale long enough to be noticed.
  if (_lastIdleProbeMs > 0 && (now - _lastIdleProbeMs) < 2000)
      return;

  _lastIdleProbeMs = now;

  const int before = _paintedUpdate;
  repaint(contentsRect());
  if (_paintedUpdate == before)
  {
      rlog("force-idle", _imgUpdates, _paintedUpdate);
      forceRepaintNow();
  }
}

// Paints the whole widget straight into its backing store.  update() and
// repaint() both bail out when the platform claims the widget is not visible;
// constructing a QPainter on the widget does not consult that answer at all,
// which makes this the one path that cannot be silently swallowed.
void TerminalDisplay::forceRepaintNow()
{
  if (_inPaint || !_image || _usedColumns <= 0 || _usedLines <= 0)
      return;

  _inPaint = true;
  QTime forceClock;
  forceClock.start();
  QPainter paint(this);
  if (paint.isActive())
  {
      drawBackground(paint, contentsRect(), palette().background().color(), true);
      for (int y = 0; y < _usedLines; y++)
          drawContents(paint, rowRect(y));
      drawInputMethodPreeditString(paint, preeditRect());
      paintFilters(paint);
      paint.end();
      ++_forceCount;
      _paintedUpdate = _imgUpdates;
      memcpy(_snapshot, _image, _usedLines * _columns * sizeof(Character));
      _snapshotValid = true;
      const int forceMs = forceClock.elapsed();
      if (forceMs > 15)
          rlog("force-ms", forceMs, 0);
  }
  _inPaint = false;
}

int TerminalDisplay::textOriginX() const
{
  return contentsRect().left() + _leftMargin
         + (_contentWidth - _columns * _fontWidth) / 2;
}

// One grid row, in widget coordinates.  Same origin as drawContents(), so the
// row maps back to exactly the cells it should: (rect.top() - top) / fontHeight
// must give the row index back unchanged.
QRect TerminalDisplay::rowRect(int row) const
{
  return QRect(textOriginX(),
               contentsRect().top() + _topMargin + _fontHeight * row,
               _fontWidth * _usedColumns,
               _fontHeight);
}

// The whole character grid, without the margins.
QRect TerminalDisplay::textAreaRect() const
{
  return QRect(textOriginX(),
               contentsRect().top() + _topMargin,
               _fontWidth * _usedColumns,
               _fontHeight * _usedLines);
}

QRect TerminalDisplay::imageToWidget(const QRect& imageArea) const{
//qDebug("%s %d imageToWidget", __FILE__, __LINE__);
    QRect result;
    result.setLeft( textOriginX() + _fontWidth * imageArea.left() );
    result.setTop( contentsRect().top() + _topMargin + _fontHeight * imageArea.top() );
    result.setWidth( _fontWidth * imageArea.width() );
    result.setHeight( _fontHeight * imageArea.height() );

    return result;
}

void TerminalDisplay::blinkCursorEvent()
{
  _cursorBlinking = !_cursorBlinking;

  QRect cursorRect = imageToWidget( QRect(cursorPosition(),QSize(1,1)) ); 

  update(cursorRect);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                  Resizing                                 */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::resizeEvent(QResizeEvent*)
{
  updateImageSize();

  if (_symPanel && _symPanel->isOpen())
    _symPanel->popup();

  if (_imePanel && _imePanel->isOpen())
    _imePanel->popup();

  if (_keyBar && _keyBar->isOpen())
    _keyBar->popup();

  if (_outputSuspendedLabel && _outputSuspendedLabel->isVisible()) {
    _outputSuspendedLabel->adjustSize();
    _outputSuspendedLabel->move((width() - _outputSuspendedLabel->width()) / 2, 8);
    _outputSuspendedLabel->raise();
  }

  if (_imeBadge && _imeBadge->isVisible()) {
    _imeBadge->adjustSize();
    _imeBadge->move(8, 8);
    _imeBadge->raise();
  }

  if (_metaBadge && _metaArmed) {
    _metaBadge->adjustSize();
    _metaBadge->move(rect().width() - _metaBadge->width() - 8,
                     rect().height() - _metaBadge->height() - 8);
    _metaBadge->raise();
  }

  if (_dcBanner && _dcBanner->isVisible())
    layoutDisconnectBanner();
}

void TerminalDisplay::propagateSize()
{
  if (_isFixedSize)
  {
     setSize(_columns, _lines);
     QWidget::setFixedSize(sizeHint());
     parentWidget()->adjustSize();
     parentWidget()->setFixedSize(parentWidget()->sizeHint());
     return;
  }
  if (_image)
     updateImageSize();
}

// --- data/imekey.log ------------------------------------------------------
// One line per key that reaches the pinyin layer, per byte string the IME
// writes, and per pty resize. It answers the two things a screenshot cannot:
// did the key reach the application at all, and did the rows change under it
// (a full-screen TUI redraws on SIGWINCH, which looks like "it keeps adding
// lines"). Capped, so a long session cannot grow the file.
static bool imeLogLine(const QString& line)
{
	// Off unless BGSHELL_IMELOG is set.  This used to run on every key that
	// went through the pinyin layer and on every pty resize: open() + write()
	// + close() per keystroke, which on eMMC costs both latency and flash.
	static const bool enabled = !qgetenv("BGSHELL_IMELOG").isEmpty();
	if (!enabled)
		return false;

	static int n = 0;
	if (n > 800)
		return false;
	++n;
	QFile f(bgshellDataPath(QString::fromLatin1("data/imekey.log")));
	if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
		return false;
	QTextStream ts(&f);
	ts << QTime::currentTime().toString("HH:mm:ss.zzz") << ' ' << line << '\n';
	return true;
}

static void imeTraceKey(const char* what, QKeyEvent* ev, int pre)
{
	imeLogLine(QString::fromLatin1(what)
	           + " key=" + QString::number(ev->key())
	           + " text=[" + ev->text().replace('\n', "\\n") + "]"
	           + " mods=" + QString::number((int)ev->modifiers())
	           + " rep=" + QString::number(ev->isAutoRepeat() ? 1 : 0)
	           + " pre=" + QString::number(pre));
}

static void imeTraceBytes(const char* what, const char* p, int len)
{
	imeLogLine(QString::fromLatin1(what) + " len=" + QString::number(len)
	           + " bytes=" + QString::fromLatin1(QByteArray(p, len).toHex()));
}

void TerminalDisplay::updateImageSize()
{
//qDebug("%s %d updateImageSize", __FILE__, __LINE__);
  Character* oldimg = _image;
  int oldlin = _lines;
  int oldcol = _columns;

  makeImage();

  
  // copy the old image to reduce flicker
  int lines = qMin(oldlin,_lines);
  int columns = qMin(oldcol,_columns);

  if (oldimg)
  {
    for (int line = 0; line < lines; line++) 
    {
      memcpy((void*)&_image[_columns*line],
             (void*)&oldimg[oldcol*line],columns*sizeof(Character));
    }
    delete[] oldimg;
  }

  if (_screenWindow)
  	_screenWindow->setWindowLines(_lines);

  _resizing = (oldlin!=_lines) || (oldcol!=_columns);

  if ( _resizing )
  {
	  imeLogLine(QString("pty-size rows=%1 cols=%2 reserve=%3")
	             .arg(_lines).arg(_columns).arg(_bottomReserve));
  	showResizeNotification();
    emit changedContentSizeSignal(_contentHeight, _contentWidth); // expose resizeEvent
  }
  
  _resizing = false;
}

//showEvent and hideEvent are reimplemented here so that it appears to other classes that the 
//display has been resized when the display is hidden or shown.
//
//this allows  
//TODO: Perhaps it would be better to have separate signals for show and hide instead of using
//the same signal as the one for a content size change 
void TerminalDisplay::showEvent(QShowEvent*)
{
    // Output arrived while this tab was in the background and updateImage()
    // skipped it.  Catch up now, in one go: resize first (the grid may have
    // changed while hidden) and then repaint everything.
    if (_needsFullRepaint)
    {
        _needsFullRepaint = false;
        updateImageSize();
        updateImage();
        update();
    }
    emit changedContentSizeSignal(_contentHeight,_contentWidth);
}
void TerminalDisplay::hideEvent(QHideEvent*)
{
    emit changedContentSizeSignal(_contentHeight,_contentWidth);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Scrollbar                                  */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::scrollBarPositionChanged(int)
{
  if ( !_screenWindow ) 
      return;

  _screenWindow->scrollTo( _scrollBar->value() );

  // if the thumb has been moved to the bottom of the _scrollBar then set
  // the display to automatically track new output, 
  // that is, scroll down automatically
  // to how new _lines as they are added
  const bool atEndOfOutput = (_scrollBar->value() == _scrollBar->maximum());
  _screenWindow->setTrackOutput( atEndOfOutput );

  updateImage();
}

void TerminalDisplay::setScroll(int cursor, int slines)
{
//qDebug("%s %d setScroll", __FILE__, __LINE__);
  // update _scrollBar if the range or value has changed,
  // otherwise return
  //
  // setting the range or value of a _scrollBar will always trigger
  // a repaint, so it should be avoided if it is not necessary
  if ( _scrollBar->minimum() == 0                 &&
       _scrollBar->maximum() == (slines - _lines) &&
       _scrollBar->value()   == cursor )
  {
        return;
  }

  disconnect(_scrollBar, SIGNAL(valueChanged(int)), this, SLOT(scrollBarPositionChanged(int)));
  _scrollBar->setRange(0,slines - _lines);
  _scrollBar->setSingleStep(1);
  _scrollBar->setPageStep(_lines);
  _scrollBar->setValue(cursor);
  connect(_scrollBar, SIGNAL(valueChanged(int)), this, SLOT(scrollBarPositionChanged(int)));
}

void TerminalDisplay::setScrollBarPosition(ScrollBarPosition position)
{
  if (_scrollbarLocation == position) {
//      return; 
  }
 
  if ( position == NoScrollBar )
     _scrollBar->hide();
  else 
     _scrollBar->show(); 

  _topMargin = _leftMargin = 1;
  _scrollbarLocation = position;
  
  propagateSize();
  update();
}

// Diagnostics for the touch/drag work: a capped number of lines into
// data/touchdrag.log, so a long session cannot grow the file.
static void tsTrace(const char* what, int a = 0, int b = 0)
{
  static int n = 0;
  if (n > 300)
    return;
  ++n;
  QFile f(bgshellDataPath(QString::fromLatin1("data/touchdrag.log")));
  if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
    return;
  QTextStream ts(&f);
  ts << QTime::currentTime().toString("HH:mm:ss.zzz") << ' '
     << QString::fromLatin1(what) << " a=" << a << " b=" << b << '\n';
}

void TerminalDisplay::mousePressEvent(QMouseEvent* ev)
{
  // A finger on BB10 arrives here as a plain mouse drag - the platform sends
  // QTouchEvent only for the two-finger gestures - so the single-finger
  // gestures (tap, drag-to-scroll, double tap, long press) are handled on
  // this path. Blocking the mouse events here would leave the finger with
  // no working gesture at all.

  if (ev->button() == Qt::LeftButton)
  {
    _tsStart     = ev->pos();
    _tsMoved     = false;
    _tsScrolling = false;
    _tsLongFired = false;
    _tsScrollAcc = 0;
    _tsDragLastY = ev->pos().y();
    _tsLongStage = 0;
    _tsMenuShown = false;
    tsTrace("press", ev->pos().y(), _scrollBar->value());

    if (!_tsLongTimer)
    {
      _tsLongTimer = new QTimer(this);
      _tsLongTimer->setSingleShot(true);
      connect(_tsLongTimer, SIGNAL(timeout()), this, SLOT(onTouchLongPress()));
    }
    _tsLongTimer->start(kHoldLineMs);
  }

  if ( _possibleTripleClick && (ev->button()==Qt::LeftButton) ) {
    mouseTripleClickEvent(ev);
    return;
  }

  if ( !contentsRect().contains(ev->pos()) ) return;
  
  if ( !_screenWindow ) return;

  int charLine;
  int charColumn;
  getCharacterPosition(ev->pos(),charLine,charColumn);
  QPoint pos = QPoint(charColumn,charLine);

  if ( ev->button() == Qt::LeftButton)
  {
    _lineSelectionMode = false;
    _wordSelectionMode = false;

    emit isBusySelecting(true); // Keep it steady...
    // Drag only when the Control key is hold
    bool selected = false;
    
    // The receiver of the testIsSelected() signal will adjust
    // 'selected' accordingly.
    //emit testIsSelected(pos.x(), pos.y(), selected);
    
    selected =  _screenWindow->isSelected(pos.x(),pos.y());

    if ((!_ctrlDrag || ev->modifiers() & Qt::ControlModifier) && selected ) {
      // The user clicked inside selected text
      dragInfo.state = diPending;
      dragInfo.start = ev->pos();
    }
    else {
      // No reason to ever start a drag event
      dragInfo.state = diNone;

      _preserveLineBreaks = !( ( ev->modifiers() & Qt::ControlModifier ) && !(ev->modifiers() & Qt::AltModifier) );
      _columnSelectionMode = (ev->modifiers() & Qt::AltModifier) && (ev->modifiers() & Qt::ControlModifier);

      if (_mouseMarks || (ev->modifiers() & Qt::ShiftModifier))
      {
         _screenWindow->clearSelection();

        //emit clearSelectionSignal();
        pos.ry() += _scrollBar->value();
        _iPntSel = _pntSel = pos;
        _actSel = 1; // left mouse button pressed but nothing selected yet.
        
      }
      else
      {
        emit mouseSignal( 0, charColumn + 1, charLine + 1 +_scrollBar->value() -_scrollBar->maximum() , 0);
      }
    }
  }
  else if ( ev->button() == Qt::MidButton )
  {
    if ( _mouseMarks || (!_mouseMarks && (ev->modifiers() & Qt::ShiftModifier)) )
      emitSelection(true,ev->modifiers() & Qt::ControlModifier);
    else
      emit mouseSignal( 1, charColumn +1, charLine +1 +_scrollBar->value() -_scrollBar->maximum() , 0);
  }
  else if ( ev->button() == Qt::RightButton )
  {
    if (_mouseMarks || (ev->modifiers() & Qt::ShiftModifier)) 
    {
        emit configureRequest( this, 
                               ev->modifiers() & (Qt::ShiftModifier|Qt::ControlModifier), 
                               ev->pos()
                             );
    }
    else
      emit mouseSignal( 2, charColumn +1, charLine +1 +_scrollBar->value() -_scrollBar->maximum() , 0);
  }
}

QList<QAction*> TerminalDisplay::filterActions(const QPoint& position)
{
  int charLine, charColumn;
  getCharacterPosition(position,charLine,charColumn);

  Filter::HotSpot* spot = _filterChain->hotSpotAt(charLine,charColumn);

  return spot ? spot->actions() : QList<QAction*>();
}

void TerminalDisplay::mouseMoveEvent(QMouseEvent* ev)
{
  // BB10 delivers the finger as a plain mouse drag (no QTouchEvent at all
  // on this platform), so the scroll gesture has to be recognised here.
  // Once the press has travelled past the tap slop it is a scroll and can
  // no longer turn into a selection halfway down the screen.
  if ((ev->buttons() & Qt::LeftButton) && _tsLongFired)
  {
    if (!_tsMoved && (ev->pos() - _tsStart).manhattanLength() > 12)
    {
      _tsMoved = true;
      _tsLongTimer->stop();
      tsTrace("longpress-select", ev->pos().y(), 0);
    }
    if (_tsMoved)
    {
      extendTouchSelection(ev->pos());
      ev->accept();
      return;
    }
    // Long press fired but the finger has not left the tap slop yet: this is
    // neither a scroll nor a selection, and it must not fall through to the
    // mouseSignal branch below - vim/htop would see phantom drag events.
    ev->accept();
    return;
  }

  if ((ev->buttons() & Qt::LeftButton) && !_tsLongFired)
  {
    if (!_tsMoved && (ev->pos() - _tsStart).manhattanLength() > 12)
    {
      _tsMoved     = true;
      _tsScrolling = true;
      _tsScrollAcc = 0;
      _tsDragLastY = _tsStart.y();
      _actSel      = 0;
      if (_tsLongTimer)
        _tsLongTimer->stop();
      if (_screenWindow)
        _screenWindow->clearSelection();
      tsTrace("scroll-begin", _fontHeight, _scrollBar->maximum());
      update();
    }

    if (_tsScrolling)
    {
      qreal step = (_fontHeight > 4) ? _fontHeight : 20;
      _tsScrollAcc += (_tsDragLastY - ev->pos().y());   // finger up => forward
      _tsDragLastY = ev->pos().y();
      int lines = (int)(_tsScrollAcc / step);
      if (lines != 0)
      {
        _tsScrollAcc -= lines * step;
        if (!scrollAlternateScreen(lines))
          _scrollBar->setValue(_scrollBar->value() + lines);
        update();
      }
      ev->accept();
      return;
    }
  }

  int charLine = 0;
  int charColumn = 0;

  getCharacterPosition(ev->pos(),charLine,charColumn); 

  // handle filters
  // change link hot-spot appearance on mouse-over
  Filter::HotSpot* spot = _filterChain->hotSpotAt(charLine,charColumn);
  if ( spot && spot->type() == Filter::HotSpot::Link)
  {
    QRect previousHotspotArea = _mouseOverHotspotArea;
    _mouseOverHotspotArea.setCoords( qMin(spot->startColumn() , spot->endColumn()) * _fontWidth,
                                     spot->startLine() * _fontHeight,
                                     qMax(spot->startColumn() , spot->endColumn()) * _fontHeight,
                                     (spot->endLine()+1) * _fontHeight );

    // display tooltips when mousing over links
    // TODO: Extend this to work with filter types other than links
    const QString& tooltip = spot->tooltip();
    if ( !tooltip.isEmpty() )
    {
        QToolTip::showText( mapToGlobal(ev->pos()) , tooltip , this , _mouseOverHotspotArea );
    }

    update( _mouseOverHotspotArea | previousHotspotArea );
  }
  else if ( _mouseOverHotspotArea.isValid() )
  {
        update( _mouseOverHotspotArea );
        // set hotspot area to an invalid rectangle
        _mouseOverHotspotArea = QRect();
  }
  
  // for auto-hiding the cursor, we need mouseTracking
  if (ev->buttons() == Qt::NoButton ) return;

  // if the terminal is interested in mouse movements 
  // then emit a mouse movement signal, unless the shift
  // key is being held down, which overrides this.
  if (!_mouseMarks && !(ev->modifiers() & Qt::ShiftModifier))
  {
	int button = 3;
	if (ev->buttons() & Qt::LeftButton)
		button = 0;
	if (ev->buttons() & Qt::MidButton)
		button = 1;
	if (ev->buttons() & Qt::RightButton)
		button = 2;

        
        emit mouseSignal( button, 
                        charColumn + 1,
                        charLine + 1 +_scrollBar->value() -_scrollBar->maximum(),
			 1 );
      
	return;
  }
      
  if (dragInfo.state == diPending) 
  {
    // we had a mouse down, but haven't confirmed a drag yet
    // if the mouse has moved sufficiently, we will confirm

   int distance = 10; //KGlobalSettings::dndEventDelay();
   if ( ev->x() > dragInfo.start.x() + distance || ev->x() < dragInfo.start.x() - distance ||
        ev->y() > dragInfo.start.y() + distance || ev->y() < dragInfo.start.y() - distance) 
   {
      // we've left the drag square, we can start a real drag operation now
      emit isBusySelecting(false); // Ok.. we can breath again.
      
       _screenWindow->clearSelection();
      doDrag();
    }
    return;
  } 
  else if (dragInfo.state == diDragging) 
  {
    // this isn't technically needed because mouseMoveEvent is suppressed during
    // Qt drag operations, replaced by dragMoveEvent
    return;
  }

  if (_actSel == 0) return;

 // don't extend selection while pasting
  if (ev->buttons() & Qt::MidButton) return;

  extendSelection( ev->pos() );
}

#if 0
void TerminalDisplay::setSelectionEnd()
{
  extendSelection( _configureRequestPoint );
}
#endif

void TerminalDisplay::extendSelection( const QPoint& position )
{
  QPoint pos = position;

  if ( !_screenWindow )
      return;

  //if ( !contentsRect().contains(ev->pos()) ) return;
  QPoint tL  = contentsRect().topLeft();
  int    tLx = tL.x();
  int    tLy = tL.y();
  int    scroll = _scrollBar->value();

  // we're in the process of moving the mouse with the left button pressed
  // the mouse cursor will kept caught within the bounds of the text in
  // this widget.

  // Adjust position within text area bounds. See FIXME above.
  QPoint oldpos = pos;
  if ( pos.x() < textOriginX() )                  
      pos.setX( textOriginX() );
  if ( pos.x() > textOriginX()+_usedColumns*_fontWidth-1 ) 
      pos.setX( textOriginX()+_usedColumns*_fontWidth );
  if ( pos.y() < tLy+_topMargin )                   
      pos.setY( tLy+_topMargin );
  if ( pos.y() > tLy+_topMargin+_usedLines*_fontHeight-1 )    
      pos.setY( tLy+_topMargin+_usedLines*_fontHeight-1 );

  if ( pos.y() == tLy+_topMargin+_usedLines*_fontHeight-1 )
  {
    _scrollBar->setValue(_scrollBar->value()+yMouseScroll); // scrollforward
  }
  if ( pos.y() == tLy+_topMargin )
  {
    _scrollBar->setValue(_scrollBar->value()-yMouseScroll); // scrollback
  }

  int charColumn = 0;
  int charLine = 0;
  getCharacterPosition(pos,charLine,charColumn);

  QPoint here = QPoint(charColumn,charLine); //QPoint((pos.x()-tLx-_leftMargin+(_fontWidth/2))/_fontWidth,(pos.y()-tLy-_topMargin)/_fontHeight);
  QPoint ohere;
  QPoint _iPntSelCorr = _iPntSel;
  _iPntSelCorr.ry() -= _scrollBar->value();
  QPoint _pntSelCorr = _pntSel;
  _pntSelCorr.ry() -= _scrollBar->value();
  bool swapping = false;

  if ( _wordSelectionMode )
  {
    // Extend to word boundaries
    int i;
    int selClass;

    bool left_not_right = ( here.y() < _iPntSelCorr.y() ||
	   here.y() == _iPntSelCorr.y() && here.x() < _iPntSelCorr.x() );
    bool old_left_not_right = ( _pntSelCorr.y() < _iPntSelCorr.y() ||
	   _pntSelCorr.y() == _iPntSelCorr.y() && _pntSelCorr.x() < _iPntSelCorr.x() );
    swapping = left_not_right != old_left_not_right;

    // Find left (left_not_right ? from here : from start)
    QPoint left = left_not_right ? here : _iPntSelCorr;
    i = loc(left.x(),left.y());
    if (i>=0 && i<_imageSize) {
      selClass = charClass(_image[i].character);
      while ( i > 0 && ((left.x()>0) || (left.y()>0 && (_lineProperties[left.y()-1] & LINE_WRAPPED) )) 
					  && charClass(_image[i-1].character) == selClass )
      { i--; if (left.x()>0) left.rx()--; else {left.rx()=_usedColumns-1; left.ry()--;} }
    }

    // Find left (left_not_right ? from start : from here)
    QPoint right = left_not_right ? _iPntSelCorr : here;
    i = loc(right.x(),right.y());
    if (i>=0 && i<_imageSize) {
      selClass = charClass(_image[i].character);
      while( i+1 < _imageSize && ((right.x()<_usedColumns-1) || (right.y()<_usedLines-1 && (_lineProperties[right.y()] & LINE_WRAPPED) )) 
					  && charClass(_image[i+1].character) == selClass )
      { i++; if (right.x()<_usedColumns-1) right.rx()++; else {right.rx()=0; right.ry()++; } }
    }

    // Pick which is start (ohere) and which is extension (here)
    if ( left_not_right )
    {
      here = left; ohere = right;
    }
    else
    {
      here = right; ohere = left;
    }
    ohere.rx()++;
  }

  if ( _lineSelectionMode )
  {
    // Extend to complete line
    bool above_not_below = ( here.y() < _iPntSelCorr.y() );

    QPoint above = above_not_below ? here : _iPntSelCorr;
    QPoint below = above_not_below ? _iPntSelCorr : here;

    while (above.y()>0 && (_lineProperties[above.y()-1] & LINE_WRAPPED) )
      above.ry()--;
    while (below.y()<_usedLines-1 && (_lineProperties[below.y()] & LINE_WRAPPED) )
      below.ry()++;

    above.setX(0);
    below.setX(_usedColumns-1);

    // Pick which is start (ohere) and which is extension (here)
    if ( above_not_below )
    {
      here = above; ohere = below;
    }
    else
    {
      here = below; ohere = above;
    }

    QPoint newSelBegin = QPoint( ohere.x(), ohere.y() );
    swapping = !(_tripleSelBegin==newSelBegin);
    _tripleSelBegin = newSelBegin;

    ohere.rx()++;
  }

  int offset = 0;
  if ( !_wordSelectionMode && !_lineSelectionMode )
  {
    int i;
    int selClass;

    bool left_not_right = ( here.y() < _iPntSelCorr.y() ||
	   here.y() == _iPntSelCorr.y() && here.x() < _iPntSelCorr.x() );
    bool old_left_not_right = ( _pntSelCorr.y() < _iPntSelCorr.y() ||
	   _pntSelCorr.y() == _iPntSelCorr.y() && _pntSelCorr.x() < _iPntSelCorr.x() );
    swapping = left_not_right != old_left_not_right;

    // Find left (left_not_right ? from here : from start)
    QPoint left = left_not_right ? here : _iPntSelCorr;

    // Find left (left_not_right ? from start : from here)
    QPoint right = left_not_right ? _iPntSelCorr : here;
    if ( right.x() > 0 && !_columnSelectionMode )
    {
      i = loc(right.x(),right.y());
      if (i>=0 && i<_imageSize) {
        selClass = charClass(_image[i-1].character);
        if (selClass == ' ')
        {
          while ( i+1 < _imageSize && right.x() < _usedColumns-1 && charClass(_image[i+1].character) == selClass && (right.y()<_usedLines-1) && 
						  !(_lineProperties[right.y()] & LINE_WRAPPED))
          { i++; right.rx()++; }
          if (right.x() < _usedColumns-1)
            right = left_not_right ? _iPntSelCorr : here;
          else
            right.rx()++;  // will be balanced later because of offset=-1;
        }
      }
    }

    // Pick which is start (ohere) and which is extension (here)
    if ( left_not_right )
    {
      here = left; ohere = right; offset = 0;
    }
    else
    {
      here = right; ohere = left; offset = -1;
    }
  }

  if ((here == _pntSelCorr) && (scroll == _scrollBar->value())) return; // not moved

  if (here == ohere) return; // It's not left, it's not right.

  if ( _actSel < 2 || swapping )
  {
    if ( _columnSelectionMode && !_lineSelectionMode && !_wordSelectionMode )
    {
        _screenWindow->setSelectionStart( ohere.x() , ohere.y() , true );
    }
    else
    {
        _screenWindow->setSelectionStart( ohere.x()-1-offset , ohere.y() , false );
    }

  }

  _actSel = 2; // within selection
  _pntSel = here;
  _pntSel.ry() += _scrollBar->value();

  if ( _columnSelectionMode && !_lineSelectionMode && !_wordSelectionMode )
  {
     _screenWindow->setSelectionEnd( here.x() , here.y() );
  }
  else
  {
     _screenWindow->setSelectionEnd( here.x()+offset , here.y() );
  }

}

void TerminalDisplay::mouseReleaseEvent(QMouseEvent* ev)
{
    if (_tsLongTimer)
        _tsLongTimer->stop();

    // The hold timer may already have opened the menu while the finger was
    // still down. This release belongs to that press: swallow it, otherwise
    // the menu that sits below the finger takes it as a click on entry one.
    if (ev->button() == Qt::LeftButton && _tsMenuShown)
    {
        _tsMenuShown = false;
        _tsLongFired = false;
        _tsLongStage = 0;
        ev->accept();
        return;
    }

    // A long press that did not turn into a drag opens the copy/paste menu
    // here, on release: a menu popped while the finger is still down would
    // take that release as a click on its first entry.
    if (ev->button() == Qt::LeftButton && _tsLongFired && !_tsScrolling && !_tsMoved)
    {
        _tsLongFired = false;
        _actSel      = 0;
        dragInfo.state = diNone;
        tsTrace("longpress-menu", _tsStart.y(), 0);
        showTouchMenu(_tsStart);
        ev->accept();
        return;
    }

    if (_tsScrolling || _tsMoved)
    {
        _tsScrolling = false;
        _tsMoved     = false;
        _tsLongFired = false;
        _actSel      = 0;
        dragInfo.state = diNone;
        emit isBusySelecting(false);
        tsTrace("scroll-end", _scrollBar->value(), _scrollBar->maximum());
        ev->accept();
        return;
    }

    if ( !_screenWindow )
        return;

    int charLine;
    int charColumn;
    getCharacterPosition(ev->pos(),charLine,charColumn);

  if ( ev->button() == Qt::LeftButton)
  {
    emit isBusySelecting(false); 
    if(dragInfo.state == diPending)
    {
      // We had a drag event pending but never confirmed.  Kill selection
       _screenWindow->clearSelection();
      //emit clearSelectionSignal();
    }
    else
    {
      if ( _actSel > 1 )
      {
          setSelection(  _screenWindow->selectedText(_preserveLineBreaks)  );
      }

      _actSel = 0;

      //FIXME: emits a release event even if the mouse is
      //       outside the range. The procedure used in `mouseMoveEvent'
      //       applies here, too.

      if (!_mouseMarks && !(ev->modifiers() & Qt::ShiftModifier))
        emit mouseSignal( 3, // release
                        charColumn + 1,
                        charLine + 1 +_scrollBar->value() -_scrollBar->maximum() , 0);
    }
    dragInfo.state = diNone;
  }
  
  
  if ( !_mouseMarks && 
       ((ev->button() == Qt::RightButton && !(ev->modifiers() & Qt::ShiftModifier))
                        || ev->button() == Qt::MidButton) ) 
  {
    emit mouseSignal( 3, 
                      charColumn + 1, 
                      charLine + 1 +_scrollBar->value() -_scrollBar->maximum() , 
                      0);
  }
}

void TerminalDisplay::getCharacterPosition(const QPoint& widgetPoint,int& line,int& column) const
{

    column = (widgetPoint.x() + _fontWidth/2 - textOriginX()) / _fontWidth;
    line = (widgetPoint.y()-contentsRect().top()-_topMargin) / _fontHeight;

    if ( line < 0 )
        line = 0;
    if ( column < 0 )
        column = 0;

    if ( line >= _usedLines )
        line = _usedLines-1;

    // the column value returned can be equal to _usedColumns, which
    // is the position just after the last character displayed in a line.
    //
    // this is required so that the user can select characters in the right-most
    // column (or left-most for right-to-left input)
    if ( column > _usedColumns )
        column = _usedColumns;
}

void TerminalDisplay::updateLineProperties()
{
    if ( !_screenWindow ) 
        return;

    _lineProperties = _screenWindow->getLineProperties();    
}

void TerminalDisplay::mouseDoubleClickEvent(QMouseEvent* ev)
{

  if ( ev->button() != Qt::LeftButton) return;
  if ( !_screenWindow ) return;

  // pass on double click as one click when the application owns the mouse
  if (!_mouseMarks && !(ev->modifiers() & Qt::ShiftModifier))
  {
    int charLine = 0;
    int charColumn = 0;
    getCharacterPosition(ev->pos(),charLine,charColumn);
    emit mouseSignal( 0,
                      charColumn + 1,
                      charLine + 1 +_scrollBar->value() -_scrollBar->maximum(),
                      0 );
    return;
  }

  selectWordAt( ev->pos() );

  _possibleTripleClick=true;

  QTimer::singleShot(QApplication::doubleClickInterval(),this,
                     SLOT(tripleClickTimeout()));
}

// vi, less, top, mc, claude, pi ... all run on the alternate screen, which is
// created without a history scroll (Emulation only ever calls setScroll() on
// _screen[0]).  Dragging or wheeling the viewport there changes nothing,
// because the scroll bar's range is 0 - it looks like the terminal simply
// refuses to scroll.
//
// xterm has the same situation and solves it with "alternate scroll" (DECSET
// 1007, on by default): a wheel notch becomes an Up/Down key press, so the
// application scrolls itself.  We do the same, and if the application asked
// for mouse tracking we send the wheel buttons it is waiting for instead.
//
// lines > 0 scrolls forward (finger up), < 0 backward.  Returns true when the
// gesture was consumed; false means the caller should scroll normally.
bool TerminalDisplay::scrollAlternateScreen(int lines)
{
	if (!_screenWindow)
		return false;

	Screen* scr = _screenWindow->screen();
	if (!scr || !scr->isAlternateScreen())
		return false;

	if (lines == 0)
		return true;      // alternate screen: never fall back to the 0-range bar

	// One key per line, but capped: a fast flick must not fire forty of them.
	int n = qAbs(lines);
	if (n > 10)
		n = 10;

	if (!_mouseMarks)
	{
		// The application asked for mouse reports (claude, pi, mc ...): send
		// real wheel events, button 4 = up, 5 = down.  Arrow keys here would
		// walk its input history instead of scrolling the view - which is
		// exactly the "drag selects text in the prompt" complaint.
		const int cx = (_usedColumns > 1) ? _usedColumns / 2 : 1;
		const int cy = (_usedLines   > 1) ? _usedLines   / 2 : 1;
		for (int i = 0; i < n; ++i)
			emit mouseSignal(lines > 0 ? 5 : 4, cx, cy, 0);
		return true;
	}

	// Every other pager (less, man, vim without mouse) scrolls with the cursor
	// keys - this is xterm's alternateScroll behaviour.
	const char up[3]   = { 0x1b, '[', 'A' };
	const char down[3] = { 0x1b, '[', 'B' };
	const char* seq = (lines > 0) ? down : up;
	for (int i = 0; i < n; ++i)
		writeInputBytes(seq, 3);
	return true;
}

void TerminalDisplay::wheelEvent( QWheelEvent* ev )
{
  if (ev->orientation() != Qt::Vertical)
    return;

  // The alternate screen has no scrollback: hand the wheel to the app.
  // One notch = three lines, which is what xterm's alternateScroll does.
  if (scrollAlternateScreen(ev->delta() > 0 ? -3 : 3))
  {
    ev->accept();
    return;
  }

  if ( _mouseMarks )
    _scrollBar->event(ev);
  else
  {
    int charLine;
    int charColumn;
    getCharacterPosition( ev->pos() , charLine , charColumn );
    
    emit mouseSignal( ev->delta() > 0 ? 4 : 5, 
                      charColumn + 1, 
                      charLine + 1 +_scrollBar->value() -_scrollBar->maximum() , 
                      0);
  }
}

void TerminalDisplay::tripleClickTimeout()
{
  _possibleTripleClick=false;
}

void TerminalDisplay::mouseTripleClickEvent(QMouseEvent* ev)
{
  if ( !_screenWindow ) return;

  int charLine;
  int charColumn;
  getCharacterPosition(ev->pos(),charLine,charColumn);
  _iPntSel = QPoint(charColumn,charLine);

  _screenWindow->clearSelection();

  _lineSelectionMode = true;
  _wordSelectionMode = false;

  _actSel = 2; // within selection
  emit isBusySelecting(true); // Keep it steady...

  while (_iPntSel.y()>0 && (_lineProperties[_iPntSel.y()-1] & LINE_WRAPPED) )
    _iPntSel.ry()--;
  
  if (_tripleClickMode == SelectForwardsFromCursor) {
    // find word boundary start
    int i = loc(_iPntSel.x(),_iPntSel.y());
    int selClass = charClass(_image[i].character);
    int x = _iPntSel.x();
    
    while ( ((x>0) || 
             (_iPntSel.y()>0 && (_lineProperties[_iPntSel.y()-1] & LINE_WRAPPED) )
            ) 
            && charClass(_image[i-1].character) == selClass )
    {
        i--; 
        if (x>0) 
            x--; 
        else 
        {
            x=_columns-1; 
            _iPntSel.ry()--;
        } 
    }

    _screenWindow->setSelectionStart( x , _iPntSel.y() , false );
    _tripleSelBegin = QPoint( x, _iPntSel.y() );
  }
  else if (_tripleClickMode == SelectWholeLine) {
    _screenWindow->setSelectionStart( 0 , _iPntSel.y() , false );
    _tripleSelBegin = QPoint( 0, _iPntSel.y() );
  }

  while (_iPntSel.y()<_lines-1 && (_lineProperties[_iPntSel.y()] & LINE_WRAPPED) )
    _iPntSel.ry()++;
  
  _screenWindow->setSelectionEnd( _columns - 1 , _iPntSel.y() );

  setSelection(_screenWindow->selectedText(_preserveLineBreaks));

  _iPntSel.ry() += _scrollBar->value();
}


bool TerminalDisplay::focusNextPrevChild( bool next )
{
  if (next)
    return false; // This disables changing the active part in konqueror
                  // when pressing Tab
  return QWidget::focusNextPrevChild( next );
}


int TerminalDisplay::charClass(quint16 ch) const
{
    QChar qch=QChar(ch);
    if ( qch.isSpace() ) return ' ';

    if ( qch.isLetterOrNumber() || _wordCharacters.contains(qch, Qt::CaseInsensitive ) )
    return 'a';

    // Everything else is weird
    return 1;
}

void TerminalDisplay::setWordCharacters(const QString& wc)
{
	_wordCharacters = wc;
}

void TerminalDisplay::setUsesMouse(bool on)
{
  _mouseMarks = !on;
  setCursor( _mouseMarks ? Qt::IBeamCursor : Qt::ArrowCursor );
}
bool TerminalDisplay::usesMouse() const
{
    return !_mouseMarks;
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                               Clipboard                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

#undef KeyPress

void TerminalDisplay::emitSelection(bool useXselection,bool appendReturn)
{
  if ( !_screenWindow ) 
      return;

  QString text = QApplication::clipboard()->text(useXselection ? QClipboard::Selection :
                                                                 QClipboard::Clipboard);
  if(appendReturn)
    text.append("\r");
  if ( text.isEmpty() )
      return;

  // A paste that carries hard line breaks is handed to the shell line by
  // line, so every line runs the moment it arrives. That is almost never
  // what a stray tap on "Paste" is meant to do, so ask first. The prompt
  // also offers to join the lines, which is what most copy-from-a-web-page
  // pastes actually want.
  if (text.contains('\n') || text.contains('\r')) {
    int breaks = text.count('\n') + text.count('\r') - text.count(QString("\r\n"));
    QMessageBox box(this);
    box.setWindowTitle(QString::fromUtf8("粘贴多行"));
    box.setText(QString::fromUtf8("内容包含 %1 个换行，原样粘贴会逐行执行。").arg(breaks));
    box.setIcon(QMessageBox::Warning);
    QPushButton *bRaw  = box.addButton(QString::fromUtf8("原样粘贴"), QMessageBox::AcceptRole);
    QPushButton *bJoin = box.addButton(QString::fromUtf8("合并成一行"), QMessageBox::ActionRole);
    QPushButton *bNo   = box.addButton(QString::fromUtf8("取消"), QMessageBox::RejectRole);
    box.setDefaultButton(bNo);      // a stray Enter must never run anything
    box.exec();

    if (box.clickedButton() == bJoin) {
      text.replace(QString("\r\n"), QString(" "));
      text.replace('\n', ' ');
      text.replace('\r', ' ');
      text = text.trimmed();
      if (appendReturn)
        text.append('\r');
    } else if (box.clickedButton() != bRaw) {
      setFocus();
      return;
    }
  }

  sendPastedText(text);
}

void TerminalDisplay::sendPastedText(const QString &text)
{
  if ( !_screenWindow || text.isEmpty() )
      return;

  QString out = text;
  out.replace(QString("\r\n"), QString("\r"));   // CRLF from web copies
  out.replace("\n", "\r");
  QKeyEvent e(QEvent::KeyPress, 0, Qt::NoModifier, out);
  emit keyPressedSignal(&e); // expose as a big fat keypress event

  _screenWindow->clearSelection();
  setFocus();
}

void TerminalDisplay::setSelection(const QString& t)
{
  QApplication::clipboard()->setText(t, QClipboard::Selection);
}

void TerminalDisplay::copyClipboard()
{
  if ( !_screenWindow )
      return;

  QString text = _screenWindow->selectedText(_preserveLineBreaks);
  QApplication::clipboard()->setText(text);
}

void TerminalDisplay::pasteClipboard()
{
  emitSelection(false,false);
}

void TerminalDisplay::pasteSelection()
{
  emitSelection(true,false);
}

/* ------------------------------------------------------------------------- */
/*                                                                           */
/*                                Keyboard                                   */
/*                                                                           */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::setFlowControlWarningEnabled( bool enable )
{
	_flowControlWarningEnabled = enable;
	
	// if the dialog is currently visible and the flow control warning has 
	// been disabled then hide the dialog
	if (!enable)
		outputSuspended(false);
}

// ---------------------------------------------------------------------------
// Term50-style key layer, ported from Term50's metamode/chord scheme.
//
// The on-screen soft-key bar (Ctrl+ / Tab / < / > / ^ / v / Esc) is gone.
// The right Shift is the Ctrl key, hold-only: press and hold it, hit a key,
// release.  No sticky layer, no badge, no waiting - a latched layer that
// hijacked e (Esc), v (paste) and i/o (font size) was far too easy to trip
// by accident on a phone keypad, and the CTRL badge it lit sat in the corner
// until it was double-tapped again, which read as "the terminal is stuck".
// ---------------------------------------------------------------------------
// How long after a commit an auto-repeating key still counts as part of
// the word that was just committed (see handleImeKey).
#define IME_COMMIT_GUARD_MS    400
#define META_DEFAULT_FONT_SIZE 22

// QNX keycode of the BB10 SYM key (Term50 src/terminal.h KEYCODE_BB_SYM_KEY).
// Qt has no mapping for it, so it arrives as an unmapped key / bare Escape.
#define TD_KEYCODE_BB_SYM      0xF0D3

// Every byte the terminal produces for the shell goes through here.
//
// It used to write straight to gActiveFd, the pty of whichever tab happened
// to be in front at the moment of the write.  That is fine for a keystroke
// that is handled the instant it arrives, but not for anything that was
// already sitting in the event queue when the user switched tabs: a key
// pressed just before the switch could be typed into the *new* tab's shell.
// Each display now owns a pointer to its own session and writes there.
void TerminalDisplay::writeInputBytes(const char *b, int n)
{
	if (n <= 0)
		return;
	if (_inputSession) {
		_inputSession->send(b, n);
		return;
	}
	// No session attached (should not happen for tab widgets): keep the old
	// behaviour so nothing silently stops working.
	if (gActiveFd >= 0)
		write(gActiveFd, b, n);
}

// True when this key event comes from the right-hand Shift key. On BB10 both
// Shift keys arrive as Qt::Key_Shift; the QNX keycode carried in
// nativeVirtualKey()/nativeScanCode() tells them apart.
static bool td_isRightShift(QKeyEvent *event)
{
#ifdef __QNXNTO__
	const int nv = event->nativeVirtualKey();
	const int ns = event->nativeScanCode();
	return nv == KEYCODE_RIGHT_SHIFT || ns == KEYCODE_RIGHT_SHIFT;
#else
	Q_UNUSED(event);
	return false;
#endif
}

// Send Ctrl+<key> for the key being held down while right Shift is held.
void TerminalDisplay::sendCtrlKey(QKeyEvent *event)
{
	const int key = event->key();
	unsigned char c = 0;

	switch (key) {
	case Qt::Key_Left:     { const char s[] = {0x1b, '[', '1', ';', '5', 'D'}; writeInputBytes(s, 6); return; }
	case Qt::Key_Right:    { const char s[] = {0x1b, '[', '1', ';', '5', 'C'}; writeInputBytes(s, 6); return; }
	case Qt::Key_Up:       { const char s[] = {0x1b, '[', '1', ';', '5', 'A'}; writeInputBytes(s, 6); return; }
	case Qt::Key_Down:     { const char s[] = {0x1b, '[', '1', ';', '5', 'B'}; writeInputBytes(s, 6); return; }
	case Qt::Key_Home:     { const char s[] = {0x1b, '[', '1', ';', '5', 'H'}; writeInputBytes(s, 6); return; }
	case Qt::Key_End:      { const char s[] = {0x1b, '[', '1', ';', '5', 'F'}; writeInputBytes(s, 6); return; }
	case Qt::Key_Delete:   { const char s[] = {0x1b, '[', '3', ';', '5', '~'}; writeInputBytes(s, 6); return; }
	case Qt::Key_PageUp:   { const char s[] = {0x1b, '[', '5', ';', '5', '~'}; writeInputBytes(s, 6); return; }
	case Qt::Key_PageDown: { const char s[] = {0x1b, '[', '6', ';', '5', '~'}; writeInputBytes(s, 6); return; }
	case Qt::Key_Return:
	case Qt::Key_Enter:    c = 0x0d; break;
	case Qt::Key_Backspace:c = 0x08; break;
	case Qt::Key_Tab:      c = 0x09; break;
	case Qt::Key_Escape:   c = 0x1b; break;
	case Qt::Key_Space:    { const char z = 0; writeInputBytes(&z, 1); return; }
	default:
		// A-Z, [ \ ] ^ _ all live in 0x40..0x5f, and Ctrl+<key> is key-0x40
		// (Ctrl+C = 0x03, Ctrl+D = 0x04, Ctrl+] = 0x1d ...)
		if (key >= 0x40 && key <= 0x5f)
			c = (unsigned char)(key - 0x40);
		break;
	}

	if (c)
		writeInputBytes((const char *)&c, 1);
}

void TerminalDisplay::setMetaLayer(bool on)
{
	_metaArmed = on;

	if (!_metaBadge) {
		_metaBadge = new QLabel(this);
		_metaBadge->setText(QString("CTRL"));
		// Same treatment as a pressed keycap: solid accent, dark ink.  The
		// old black plate with a neon outline was the last survivor of the
		// palette the key strip used to carry.
		_metaBadge->setStyleSheet(QString(
		    "QLabel { background-color: %1; color: %2; border: 1px solid %1;"
		    " border-radius: 6px; padding: 2px 8px; font-weight: bold;"
		    " letter-spacing: 1px; }")
		    .arg(UiTheme::hex(UiTheme::Accent),
		         UiTheme::hex(UiTheme::AccentInk)));
		_metaBadge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
		_metaBadge->setFocusPolicy(Qt::NoFocus);
		_metaBadge->adjustSize();
	}
	if (on) {
		_metaBadge->adjustSize();
		_metaBadge->move(rect().width() - _metaBadge->width() - 8,
		                rect().height() - _metaBadge->height() - 8);
		_metaBadge->raise();
	}
	_metaBadge->setVisible(on);
	update();
}

void TerminalDisplay::applyFontPixelSize(int px)
{
	if (px < 10) px = 10;
	if (px > 60) px = 60;

	if (mainWindow)
		mainWindow->nFontSize = px;

	QSettings settings;
	settings.setValue(QString("FontSize"), px);

	// The bundled Maple Mono subset covers ASCII *and* GB2312 with an exact
	// 2:1 advance ratio, which is what the double width cells assume.
	const QString family = gTerminalFontFamily.isEmpty()
	                       ? QString("Courier New") : gTerminalFontFamily;
	QFont newfont = QFont(family, 6);
	newfont.setPixelSize(px);
	newfont.setStyle(QFont::StyleNormal);
	newfont.setWeight(QFont::Normal);
	setVTFont(newfont);

	if (_metaBadge && _metaArmed)
		_metaBadge->raise();
}

void TerminalDisplay::showBindingHelp()
{
	QString help;
	help += QString::fromUtf8("实体键盘上 Shift 就是 Ctrl 键\n");
	help += QString::fromUtf8("（BB10 手机没有方向键，印着上箭头的那个键就是 Shift）\n\n");
	help += QString::fromUtf8("  按住右 Shift + <键> -> Ctrl + <键>\n");
	help += QString::fromUtf8("      c=Ctrl+C  d=Ctrl+D  z=Ctrl+Z  l=Ctrl+L\n");
	help += QString::fromUtf8("      Esc = Ctrl+[   Tab = Ctrl+I\n");
	help += QString::fromUtf8("  松开右 Shift 立即恢复普通输入（无锁定、无等待）\n");
	help += QString::fromUtf8("  左 Shift 始终是普通 Shift\n\n");
	help += QString::fromUtf8("SYM = 符号面板（点格子，或按对应字母）\n");
	help += QString::fromUtf8("      q~ w` e{ r} t[ y] u< i> o^ p%\n");
	help += QString::fromUtf8("      a= s- d* f/ g\\ h| j& k' l\"\n");
	help += QString::fromUtf8("     底部：Esc / Tab / Shift+Tab\n\n");
	help += QString::fromUtf8("Alt+Enter = 中文/EN 输入法   Alt+Space = Tab\n");
	help += QString::fromUtf8("Ctrl+Space = 同样的输入法开关\n");
	help += QString::fromUtf8("Shift+Alt+<键> = Ctrl+<键>\n\n");
	help += QString::fromUtf8("下滑菜单 -> 命令 / SSH：保存的常用命令与主机\n");
	help += QString::fromUtf8("     上滑收回，或点一下终端\n");
	help += QString::fromUtf8("  点一行，然后 运行 / 仅插入 / 连接\n");
	help += QString::fromUtf8("  连接自带 30 秒保活，掉线后顶部出现 重连 横条\n\n");
	help += QString::fromUtf8("粘贴多行内容会先问一次：\n");
	help += QString::fromUtf8("  原样粘贴（逐行执行）/ 合并成一行 / 取消\n");
	help += QString::fromUtf8("设置里可改回滚缓冲行数（500 - 10000）\n\n");
	help += QString::fromUtf8("触屏手势：\n");
	help += QString::fromUtf8("  长按屏幕    选中该行并弹出 复制 / 粘贴 菜单\n");
	help += QString::fromUtf8("  长按后拖动  扩展选区\n");
	help += QString::fromUtf8("  两指上下滑  翻看历史输出\n");
	help += QString::fromUtf8("  两指捏合/张开  缩小 / 放大字体（会记住）\n\n");
	help += QString::fromUtf8("拼音输入法（Alt+Enter，左上角出现 中 标记）：\n");
	help += QString::fromUtf8("  a-z     输入拼音（可整词：nihao -> 你好）\n");
	help += QString::fromUtf8("  1-8     选候选字    Space  取高亮候选\n");
	help += QString::fromUtf8("  = . >   下一页      - , <  上一页\n");
	help += QString::fromUtf8("          （候选条有第二页时才有效）\n");
	help += QString::fromUtf8("  点      候选条上的候选字 / < > 箭头\n");
	help += QString::fromUtf8("          候选条占终端下方两行，不遮住光标行\n");
	help += QString::fromUtf8("  Enter   按英文字母直接上屏（不切换）\n");
	help += QString::fromUtf8("  Esc     放弃组字（什么都不发送）\n");
	help += QString::fromUtf8("  触控板（Q20/Q10/Q5/Classic）：左右选候选，\n");
	help += QString::fromUtf8("           上下翻页，按下即上屏\n\n");
	help += QString::fromUtf8("字体：%1   输入法：%2（字体随包，未安装到系统）\n\n")
	         .arg(gTerminalFontFamily.isEmpty() ? QString::fromUtf8("Courier New（未找到中文字形）")
	                                            : gTerminalFontFamily)
	         .arg(_imeOn ? QString::fromUtf8("中文") : QString("EN"));
	help += QString::fromUtf8("最后按下的 Shift：native=0x%1 scan=0x%2 右Shift=%3\n")
	         .arg(_lastShiftNative, 0, 16)
	         .arg(_lastShiftScan, 0, 16)
	         .arg(_lastShiftWasRight ? QString::fromUtf8("是") : QString::fromUtf8("否"));

	// A plain message box would clip the bottom of this much text on the
	// 720x720 screen, so the help gets its own scrollable window.
	QDialog dlg(this);
	dlg.setWindowTitle(QString::fromUtf8("按键说明"));
	dlg.setStyleSheet(QString("QDialog { background-color: %1; }")
	                      .arg(UiTheme::hex(UiTheme::Bg)));

	QVBoxLayout *lay = new QVBoxLayout(&dlg);
	lay->setContentsMargins(20, 16, 20, 18);
	lay->setSpacing(14);

	lay->addWidget(UiTheme::newHeader(&dlg, QString::fromUtf8("按键说明"),
	                                  QString::fromUtf8("上下滑动查看全部")));

	QPlainTextEdit *view = new QPlainTextEdit(&dlg);
	view->setReadOnly(true);
	view->setPlainText(help);
	view->setLineWrapMode(QPlainTextEdit::NoWrap);
	view->setFrameShape(QFrame::NoFrame);

	QFont hf = UiTheme::monoFont(18);
	view->setFont(hf);
	lay->addWidget(view, 1);

	QPushButton *btnClose = new QPushButton(QString::fromUtf8("关闭"), &dlg);
	btnClose->setObjectName(QString("primary"));
	btnClose->setMinimumHeight(72);
	btnClose->setFocusPolicy(Qt::NoFocus);
	lay->addWidget(btnClose);
	connect(btnClose, SIGNAL(clicked()), &dlg, SLOT(accept()));

	dlg.resize(qMin(width() - 40, 900), qMin(height() - 40, 1200));
	dlg.exec();
}

void TerminalDisplay::handleMetaKey(QKeyEvent *event)
{
	const int key = event->key();
	unsigned char c = 0;
	bool keep = false;

	switch (key) {
	/* --- Term50 metamode_keys: sticky arrow keys (k/j/l/h) ------------- */
	case Qt::Key_H: { const char s[] = {0x1b, '[', 'D'}; writeInputBytes(s, 3); keep = true; break; }
	case Qt::Key_J: { const char s[] = {0x1b, '[', 'B'}; writeInputBytes(s, 3); keep = true; break; }
	case Qt::Key_K: { const char s[] = {0x1b, '[', 'A'}; writeInputBytes(s, 3); keep = true; break; }
	case Qt::Key_L: { const char s[] = {0x1b, '[', 'C'}; writeInputBytes(s, 3); keep = true; break; }
	case Qt::Key_Left:  { const char s[] = {0x1b, '[', 'D'}; writeInputBytes(s, 3); keep = true; break; }
	case Qt::Key_Right: { const char s[] = {0x1b, '[', 'C'}; writeInputBytes(s, 3); keep = true; break; }
	case Qt::Key_Up:    { const char s[] = {0x1b, '[', 'A'}; writeInputBytes(s, 3); keep = true; break; }
	case Qt::Key_Down:  { const char s[] = {0x1b, '[', 'B'}; writeInputBytes(s, 3); keep = true; break; }

	/* --- Term50 metamode_keys: one-shot actions ----------------------- */
	case Qt::Key_E: c = 0x1b; break;                       /* Esc             */
	case Qt::Key_S: c = 0x0c; break;                       /* rescreen ~ C-L  */
	case Qt::Key_V: pasteClipboard(); break;               /* paste_clipboard */
	case Qt::Key_I: applyFontPixelSize(mainWindow->nFontSize + 2); break;
	case Qt::Key_O: applyFontPixelSize(mainWindow->nFontSize - 2); break;
	case Qt::Key_Z: applyFontPixelSize(META_DEFAULT_FONT_SIZE);    break;
	case Qt::Key_R: {                                      /* reload_config   */
		QSettings settings;
		int fs = settings.value(QString("FontSize")).toInt();
		applyFontPixelSize(fs > 0 ? fs : META_DEFAULT_FONT_SIZE);
		break;
	}
	case Qt::Key_Question: showBindingHelp(); break;        /* help_overlay    */

	/* --- plain control characters ------------------------------------- */
	case Qt::Key_Escape:    c = 0x1b; break;
	case Qt::Key_Tab:       c = 0x09; break;
	case Qt::Key_Return:
	case Qt::Key_Enter:     c = 0x0d; break;
	case Qt::Key_Backspace: c = 0x7f; break;

	default:
		/* Ctrl+<key>: A-Z as well as [ \ ] ^ _ all sit in 0x40..0x5f and
		 * Ctrl+<key> is key-0x40 (Ctrl+C = 0x03, Ctrl+] = 0x1d). */
		if (key >= 0x40 && key <= 0x5f)
			c = (unsigned char)(key - 0x40);
		break;
	}

	if (c)
		writeInputBytes((const char *)&c, 1);
	if (!keep)
		setMetaLayer(false);
	event->accept();
}

// ---------------------------------------------------------------------------
// Term50 symmenu overlay (SYM key). The grid itself lives in symbolpanel.cpp.
// ---------------------------------------------------------------------------
void TerminalDisplay::showSymbolPanel()
{
	if (!_symPanel) {
		_symPanel = new CSymbolPanel(this);
		connect(_symPanel, SIGNAL(symbolChosen(QString)),
		        this, SLOT(onSymbolChosen(QString)));
		connect(_symPanel, SIGNAL(controlKeyChosen(QString,bool)),
		        this, SLOT(onSymbolControlKey(QString,bool)));
	}
	_symPanel->popup();
}

void TerminalDisplay::closeSymbolPanel()
{
	if (_symPanel)
		_symPanel->dismiss();
	setFocus();
}

// Esc / Tab / Shift+Tab tapped in the symbol grid: raw bytes to the pty.
// Tab keeps the grid up so it can be tapped a few times in a row.
void TerminalDisplay::onSymbolControlKey(const QString &bytes, bool keepOpen)
{
	const QByteArray raw = bytes.toUtf8();
	writeInputBytes(raw.constData(), raw.size());
	if (keepOpen)
		setFocus();
	else
		closeSymbolPanel();
}

void TerminalDisplay::insertSymbolText(const QString &text)
{
	const QByteArray utf8 = text.toUtf8();
	writeInputBytes(utf8.constData(), utf8.size());
	closeSymbolPanel();
}

void TerminalDisplay::onSymbolChosen(const QString &text)
{
	insertSymbolText(text);
}

// ---------------------------------------------------------------------------
// Chinese input method (Alt+Enter). The engine is Term50's own cjk_ime.c
// (copied in from src/Term50/src), so phrases ("nihao" -> 你好), syllable
// segmentation ("woaini") and the learned candidate order are identical to
// Term50. The candidate strip is imepanel.cpp.
// ---------------------------------------------------------------------------
static int imeSymForEvent(QKeyEvent *event)
{
	switch (event->key()) {
	case Qt::Key_Escape:    return 0x1b;
	case Qt::Key_Backspace: return 0x7f;
	case Qt::Key_Return:
	case Qt::Key_Enter:     return '\r';
	case Qt::Key_Space:     return ' ';
	default: break;
	}

	const QString text = event->text();
	if (text.size() == 1) {
		const ushort u = text.at(0).unicode();
		if (u < 0x80)
			return (int)u;          // a-z, 1-9, - = , . [ ] and friends
	}
	if (event->key() >= Qt::Key_A && event->key() <= Qt::Key_Z)
		return 'a' + (event->key() - Qt::Key_A);
	return 0;
}

// The Alt layer of the BB10 phone keyboards: the number row lives on the
// letter keys (Alt+W is 1, Alt+E is 2, Alt+R is 3, Alt+S is 4, Alt+D is 5,
// Alt+F is 6, Alt+Z is 7, Alt+X is 8, Alt+C is 9) and the punctuation of the
// layer sits next to them. keyPressEvent sends the character of the layer to
// the shell; the pinyin engine asks the same table for the digit, because on
// these keyboards the Alt layer is the only way to reach a digit at all.
static char altLayerChar(int key)
{
	switch (key) {
	case Qt::Key_Q:      return '#';
	case Qt::Key_W:      return '1';
	case Qt::Key_E:      return '2';
	case Qt::Key_R:      return '3';
	case Qt::Key_T:      return '(';
	case Qt::Key_Y:      return ')';
	case Qt::Key_U:      return '_';
	case Qt::Key_I:      return '-';
	case Qt::Key_O:      return '+';
	case Qt::Key_P:      return '@';
	case Qt::Key_A:      return '*';
	case Qt::Key_S:      return '4';
	case Qt::Key_D:      return '5';
	case Qt::Key_F:      return '6';
	case Qt::Key_G:      return '/';
	case Qt::Key_H:      return ':';
	case Qt::Key_J:      return ';';
	case Qt::Key_K:      return '\'';
	case Qt::Key_L:      return '"';
	case Qt::Key_Z:      return '7';
	case Qt::Key_X:      return '8';
	case Qt::Key_C:      return '9';
	case Qt::Key_V:      return '?';
	case Qt::Key_B:      return '!';
	case Qt::Key_N:      return ',';
	case Qt::Key_M:      return '.';
	case Qt::Key_Dollar: return '`';
	case 0x30:           return '0';
	default: break;
	}
	return 0;
}

// The digit of the Alt layer, or 0 when the key carries none.
static char altLayerDigit(int key)
{
	const char c = altLayerChar(key);
	return (c >= '1' && c <= '9') ? c : 0;
}

// The digit an Alt chord carries. textChar is the ASCII code of the key text
// when there is one (the layout may already have turned the chord into a
// character), 0 otherwise. 0 means: the chord carries no digit.
static char imeAltLayerDigit(int key, int textChar)
{
	if (textChar >= '1' && textChar <= '9')
		return (char)textChar;
	return altLayerDigit(key);
}

// A modifier key pressed on its own: no character comes with it. The phone
// keyboards latch Alt and Shift - the press of the modifier arrives first,
// the key that follows carries it - so such an event must never be taken
// for "a key the engine cannot use".
static bool imeIsModifierOnlyKey(QKeyEvent *event)
{
	if (!event->text().isEmpty())
		return false;
	switch (event->key()) {
	case Qt::Key_Alt:
	case Qt::Key_Control:
	case Qt::Key_Shift:
	case Qt::Key_Meta:
		return true;
	default:
		break;
	}
	return false;
}

// `,` `.` `-` `[` `]` `=` are cjk_ime's page keys: while a composition
// runs the engine turns the candidate strip with them. With a single page
// there is nothing to turn, and Term50's engine swallows the key anyway,
// which used to eat the comma of "hello, world". So the widget decides: a
// page key only belongs to the engine when there really is a second page,
// otherwise it is ordinary punctuation (the letters typed so far go out
// first, then the shell gets the key). Kept as a standalone function so
// tests/ can replay the same decision on a normal PC.
static bool imePageKeyHasNoPage(int sym, bool composing, int pageCount)
{
	if (sym != ',' && sym != '.' && sym != '-' &&
	    sym != '[' && sym != ']' && sym != '=')
		return false;              // not a page key at all
	return composing && pageCount <= 1;
}

static QString imePreeditText(cjk_ime_t *ime)
{
	return QString::fromUtf8(cjk_ime_preedit(ime));
}

static QStringList imePageCandidates(cjk_ime_t *ime)
{
	QStringList list;
	const int n = cjk_ime_candidate_count(ime);
	for (int i = 0; i < n; ++i)
		list << QString::fromUtf8(cjk_ime_candidate(ime, i));
	return list;
}

void TerminalDisplay::setImeMode(bool on)
{
	_imeOn = on;

	if (!_ime) {
		_ime = (cjk_ime_t*)calloc(1, sizeof(cjk_ime_t));
		cjk_ime_init(_ime);
	}

	if (!_imePanel) {
		_imePanel = new CImePanel(this);
		_imePanel->setCjkFontFamily(gTerminalFontFamily);
		connect(_imePanel, SIGNAL(candidateChosen(int)),
		        this, SLOT(onImeCandidateChosen(int)));
		connect(_imePanel, SIGNAL(pageRequested(int)),
		        this, SLOT(onImePageRequested(int)));
	}

	cjk_ime_set_enabled(_ime, on ? 1 : 0);

	if (on) {
		// Keep the strip's height free under the last row for as long as the
		// IME is on, not just while a composition runs: reserving and giving
		// the space back on every committed word would resize the pty over
		// and over and make full-screen programs redraw in a loop.
		// Show the strip right away (idle state = the "拼音" hint), so turning
		// the IME on gives immediate feedback instead of a silent two-row gap.
		refreshBottomReserve();
		refreshImePanel();
	}
	else {
		closeImePanel();
		refreshBottomReserve();
	}

	QSettings settings;
	settings.setValue(QString("ImeOn"), on);

	setFocus();
	update();
}

void TerminalDisplay::toggleImeMode()
{
	setImeMode(!_imeOn);
}

/* ------------------------------------------------------------------------- */
/*                        custom key strip                                   */
/* ------------------------------------------------------------------------- */

// The key strip and the candidate strip both live under the last row, the
// candidate strip on top of the key strip. The pty has to know about both, so
// one place adds them up and reports the new row count.
void TerminalDisplay::refreshBottomReserve()
{
	const int keyPx = (_keyBarOn && _keyBar) ? _keyBar->stripHeight() : 0;
	const int imePx = (_imeOn && _imePanel) ? _imePanel->stripHeight() : 0;

	if (_imePanel)
		_imePanel->setBottomOffset(keyPx);

	setBottomReserve(keyPx + imePx);

	if (_keyBar && _keyBarOn)
		_keyBar->popup();
}

void TerminalDisplay::setKeyBarEnabled(bool on)
{
	_keyBarOn = on;

	if (!_keyBar) {
		_keyBar = new CKeyBar(this);
		connect(_keyBar, SIGNAL(keyClicked(QByteArray)),
		        this, SLOT(onKeyBarClicked(QByteArray)));
		_keyBar->setItems(CKeyBar::loadItems());
	}

	if (on) {
		_keyBar->setItems(CKeyBar::loadItems());
		_keyBar->popup();
		_keyBar->raise();
	}
	else {
		_keyBar->dismiss();
	}

	refreshBottomReserve();
	if (_imeOn)
		refreshImePanel();

	QSettings settings;
	settings.setValue(QString("KeyBarOn"), on);

	update();
}

void TerminalDisplay::reloadKeyBar()
{
	if (!_keyBar)
		return;
	_keyBar->setItems(CKeyBar::loadItems());
	_keyBar->update();
}

// A strip button is just a byte sequence; the pty does not care whether it
// came from a key or from a tap.
void TerminalDisplay::onKeyBarClicked(const QByteArray &bytes)
{
	if (bytes.isEmpty())
		return;
	sendToShell(bytes);
}

void TerminalDisplay::closeImePanel()
{
	if (_imePanel)
		_imePanel->dismiss();
}

// The strip is drawn under the last row, not on top of it. Reserving the space
// here makes calcGeometry() compute fewer rows; updateImageSize() then reports
// the new size to the session, so the shell re-wraps exactly like it does when
// the on-screen keyboard slides over the window.
void TerminalDisplay::setBottomReserve(int px)
{
	if (px < 0)
		px = 0;
	if (px == _bottomReserve)
		return;

	_bottomReserve = px;

	if (_image) {
		// Reserving space is not a user resize: keep the size box quiet while
		// recalculating rows/cols (which reports the new size to the session).
		const bool wasSuppressed = _suppressSizeHint;
		_suppressSizeHint = true;
		updateImageSize();
		_suppressSizeHint = wasSuppressed;
		update();
	}
}

void TerminalDisplay::refreshImePanel()
{
	if (!_ime || !_imePanel)
		return;

	// An empty composition no longer hides the strip: the space under the last
	// row is already reserved, so the strip stays as a small "拼音" hint
	// instead of a blank band that appears and disappears at every word.
	const bool idleMode = cjk_ime_preedit(_ime)[0] == '\0';
	_imePanel->setState(idleMode ? QString() : imePreeditText(_ime),
	                    idleMode ? QStringList() : imePageCandidates(_ime),
	                    idleMode ? 0 : cjk_ime_candidate_page(_ime),
	                    idleMode ? 0 : cjk_ime_candidate_page_count(_ime));
	_imePanel->popup();
}

// One key through the engine: 0 = not used, 1 = used (composition changed),
// 2 = a candidate was committed and out/outLen hold its UTF-8.
void TerminalDisplay::sendImeSym(int sym)
{
	if (!_ime)
		return;

	char out[192];
	size_t outLen = 0;
	const int r = cjk_ime_handle_key(_ime, sym, 0, 1, out, sizeof(out), &outLen);

	// The strip is what the eye follows: refresh it first, then write, then
	// repaint the terminal at once so the character is not a round trip late.
	if (r != 0)
		refreshImePanel();
	if (r == 2 && outLen > 0) {
		imeTraceBytes("ime-commit", out, (int)outLen);
		writeInputBytes(out, (int)outLen);
		_imeCommitMs = QDateTime::currentMSecsSinceEpoch();
		update();
	}
}

void TerminalDisplay::onImeCandidateChosen(int index)
{
	// the engine commits through its own number keys, so a tap is "1".."8"
	sendImeSym('1' + index);
}

void TerminalDisplay::onImePageRequested(int delta)
{
	sendImeSym(delta < 0 ? '[' : ']');
}

// The QWERTY BB10 phones (Q20, Q10, Q5) and the Classic have a trackpad
// instead of a touchscreen. Its movement arrives as a JOYSTICK screen event in
// main.cpp, which calls in here first: while a composition runs the strip takes
// it, otherwise the caller sends an arrow key as before.
bool TerminalDisplay::imeTrackpadStep(int dx, int dy)
{
	const bool composing = _imeOn && _ime &&
	                       cjk_ime_preedit(_ime)[0] != '\0';

	// Nothing is being composed: the trackpad belongs to the key strip, so a
	// Q10 / Q20 user can still reach Esc / Ctrl-C without a touchscreen.
	if (!composing) {
		if (_keyBarOn && _keyBar && _keyBar->isOpen()) {
			if (dx != 0) { _keyBar->moveHighlight(dx > 0 ? 1 : -1); return true; }
			if (dy != 0) { _keyBar->moveHighlight(dy > 0 ? 1 : -1); return true; }
		}
		return false;
	}
	if (!_imePanel || !_imePanel->isOpen())
		return false;

	if (dx != 0) {
		_imePanel->moveHighlight(dx > 0 ? 1 : -1);
		return true;
	}
	if (dy != 0) {
		if (cjk_ime_candidate_page_count(_ime) > 1)
			onImePageRequested(dy > 0 ? 1 : -1);   // down = next page
		else
			_imePanel->moveHighlight(dy > 0 ? 1 : -1);
		return true;
	}
	return false;
}

bool TerminalDisplay::imeTrackpadClick()
{
	const bool composing = _imeOn && _ime &&
	                       cjk_ime_preedit(_ime)[0] != '\0';

	if (composing && _imePanel && _imePanel->isOpen()) {
		_imePanel->commitHighlighted();
		return true;
	}
	if (_keyBarOn && _keyBar && _keyBar->isOpen() && _keyBar->hasHighlight()) {
		_keyBar->commitHighlighted();
		return true;
	}
	return false;
}

/* ------------------------------------------------------------------------- */
/*                 Quick commands / saved SSH hosts                          */
/* ------------------------------------------------------------------------- */

void TerminalDisplay::sendToShell(const QByteArray &bytes)
{
	if (bytes.isEmpty())
		return;
	writeInputBytes(bytes.constData(), bytes.size());
}

void TerminalDisplay::toggleCommandPanel()
{
	if (!_cmdPanel) {
		_cmdPanel = new CCommandPanel(this);
		connect(_cmdPanel, SIGNAL(commandChosen(QString,bool)),
		        this, SLOT(onQuickCommand(QString,bool)));
		connect(_cmdPanel, SIGNAL(sshChosen(QString,QString,int,QString,QString)),
		        this, SLOT(runSshConnection(QString,QString,int,QString,QString)));
	}

	if (_cmdPanel->isOpen())
		_cmdPanel->dismiss();
	else
		_cmdPanel->popup();
}

void TerminalDisplay::onQuickCommand(const QString &command, bool run)
{
	// The sheet steps out of the way, so the output is visible at once.
	if (_cmdPanel)
		_cmdPanel->dismiss();

	// A saved snippet may contain line breaks; the pty wants a carriage return
	// for each of them, just like pressing Enter.
	QString text = command;
	text.replace("\r\n", "\n");
	text.replace('\n', '\r');

	QByteArray bytes = text.toUtf8();
	if (run)
		bytes.append('\r');
	sendToShell(bytes);
	setFocus();
}

void TerminalDisplay::runSshConnection(const QString &user, const QString &host,
                                       int port, const QString &identity,
                                       const QString &password)
{
    // accept-new only exists from OpenSSH 7.6 on.  An older client would stop
    // at an interactive "yes/no" and the phone has no comfortable way to answer
    // it, so fall back to plain "no" and keep our own known_hosts file.
    const bool acceptNew = (gSshMajor > 7) || (gSshMajor == 7 && gSshMinor >= 6);
    const QString knownHosts =
        bgshellDataPath(QString("data/.ssh/known_hosts"));

    // Reading the password off /dev/tty is the fragile part: the sandbox does
    // not always hand a controlling terminal to the child, and when it fails
    // ssh gives up on the password method *without ever asking* - the user
    // just sees "Permission denied (publickey,password)".  SSH_ASKPASS pushes
    // the secret through a helper program instead, so the prompt is optional.
    QString askpassPrefix;
    const QString askpassPass =
        bgshellDataPath(QString("data/.ssh/askpass.pass"));
    if (!password.isEmpty()) {
        const QString sshDir = bgshellDataPath(QString("data/.ssh"));
        QDir().mkpath(sshDir);
        const QString shFile = sshDir + "/askpass.sh";

        QFile pf(askpassPass);
        if (pf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            pf.write(password.toUtf8());
            pf.write("\n");
            pf.close();
            pf.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        }

        // The script carries the path, never the password, so nothing secret
        // shows up in the shell command line (which stays in the scrollback
        // and, worse, in bash's history file).
        const QByteArray body = "#!/bin/sh\ncat '" + askpassPass.toUtf8() + "'\n";
        QFile sf(shFile);
        bool need = true;
        if (sf.open(QIODevice::ReadOnly)) {
            need = (sf.readAll() != body);
            sf.close();
        }
        if (need && sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            sf.write(body);
            sf.close();
            sf.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        // REQUIRE=force is OpenSSH 8.4+; older clients ignore it and fall back
        // to the tty prompt, which is no worse than before.
        askpassPrefix = "SSH_ASKPASS='" + shFile + "' SSH_ASKPASS_REQUIRE=force"
                        " DISPLAY=:0 ";
    }

    // Password auth only works end to end with a client that understands
    // SSH_ASKPASS_REQUIRE (8.4+).  The system client on BB10 is ancient and
    // silently falls back to the tty prompt - which is exactly the "nothing
    // happens, then Permission denied" behaviour - so whenever a password is
    // involved we drive our own bundled OpenSSH instead of PATH.
    QString sshBin = "ssh";
    QString libPrefix;
    {
        const QString bundled =
            QCoreApplication::applicationDirPath() + QString("/bin/ssh");
        const QString bundledLib =
            QDir::current().absoluteFilePath(QString("app/native/lib"));
        if (!password.isEmpty() && QFile::exists(bundled)) {
            sshBin = "'" + bundled + "'";
            libPrefix = "LD_LIBRARY_PATH='" + bundledLib + "':\"$LD_LIBRARY_PATH\" ";
        }
    }

    // -v into a file (-E) keeps the screen readable while still leaving a
    // trace of what the authentication phase actually tried; a bare
    // "Permission denied" carries no information at all.
    const QString sshLog =
        bgshellDataPath(QString("data/ssh.log"));
    if (QFileInfo(sshLog).size() > 262144)
        QFile::remove(sshLog);

    QString cmd = askpassPrefix + libPrefix + sshBin +
                  QString(" -v -E '%1'"
                          " -o StrictHostKeyChecking=%2"
                          " -o UserKnownHostsFile='%3'")
                      .arg(sshLog, acceptNew ? "accept-new" : "no", knownHosts);
    cmd += " -o ServerAliveInterval=30"   // keep the link alive
           " -o ServerAliveCountMax=3"    // ~90 s before giving up
           " -o TCPKeepAlive=yes";
    if (!password.isEmpty()) {
        // A typed password means the user wants password auth: trying public
        // keys first only burns the server's MaxAuthTries, and when the budget
        // runs out ssh reports "Permission denied" before it ever asks.
        cmd += " -o PubkeyAuthentication=no";
        // One shot: a wrong password should say so once, not hammer the host
        // three times (fail2ban counts those).
        cmd += " -o NumberOfPasswordPrompts=1";
    }
    if (port > 0 && port != 22)
        cmd += QString(" -p %1").arg(port);
    if (!identity.isEmpty()) {
        QString key = identity;
        // Relative paths are written the way the user thinks of them
        // ("data/.ssh/id_rsa"); ssh would resolve them against its own cwd.
        if (QFileInfo(key).isRelative()) {
            // "data/..." means the persistent directory; anything else is
            // relative to the application folder.
            if (key.startsWith(QLatin1String("data")))
                key = bgshellDataPath(key);
            else
                key = QDir::current().absoluteFilePath(key);
        }
        QFile kf(key);
        if (kf.exists()) {
            // ssh silently refuses keys anyone else can read.
            kf.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
            cmd += " -i '" + key + "'";
            // Otherwise the agent's keys are offered first and the server may
            // drop the connection with "too many authentication failures" -
            // which looks exactly like "the key I typed does nothing".
            cmd += " -o IdentitiesOnly=yes";
        } else {
            qDebug() << "ssh: identity file not found:" << key;
        }
    }
    if (!user.isEmpty())
        cmd += " " + user + "@" + host;
    else
        cmd += " " + host;

    if (_cmdPanel)
        _cmdPanel->dismiss();

    sendToShell(cmd.toUtf8());
    sendToShell(QByteArray(1, '\r'));

    _sshTail.clear();
    _sshPwdTries = 0;

    // Remembered so the dropped-connection banner can offer "重连" without
    // the user retyping anything.
    _lastSshCmd      = cmd;
    _lastSshUser     = user;
    _lastSshHost     = host;
    _lastSshPort     = port;
    _lastSshIdentity = identity;
    _lastSshPassword = password;
    _dcShown         = false;
    _sshDiagShown    = false;
    _sshTailForDiag.clear();
    _dcTail.clear();
    hideDisconnectBanner();
    if (!password.isEmpty()) {
        _sshPendingPwd = password;
        if (!_sshPwdTimer) {
            _sshPwdTimer = new QTimer(this);
            _sshPwdTimer->setSingleShot(true);
            connect(_sshPwdTimer, SIGNAL(timeout()),
                    this, SLOT(clearPendingSshPassword()));
        }
        _sshPwdTimer->start(60000);
    } else {
        _sshPendingPwd.clear();
    }
    setFocus();
}

void TerminalDisplay::clearPendingSshPassword()
{
	_sshPendingPwd.clear();
	_sshTail.clear();
	if (_sshPwdTimer)
		_sshPwdTimer->stop();
	// The askpass helper has a second reason to exist after this: leaving the
	// plaintext password on the flash for the rest of the session is not worth
	// a feature nobody is using any more.
	QFile::remove(bgshellDataPath(QString("data/.ssh/askpass.pass")));
}

// ---------------------------------------------------------------------------
// Dropped-connection banner: a thin strip along the top that says the session
// is gone and offers to run the very same ssh command again.
// ---------------------------------------------------------------------------
void TerminalDisplay::buildDisconnectBanner()
{
	if (_dcBanner)
		return;

	QFrame *frame = new QFrame(this);
	frame->setObjectName(QString("dcBanner"));
	// Translucent so the rounded corners really round (the terminal keeps
	// painting underneath) instead of showing four grey square corners.
	frame->setAttribute(Qt::WA_TranslucentBackground, true);
	frame->setAutoFillBackground(false);
	frame->setStyleSheet(QString(
	    "QFrame#dcBanner { background-color: rgba(36, 28, 12, 240);"
	    " border: 1px solid #6b5620; border-radius: 18px; }"
	    "QLabel { color: #f2cc60; font-size: 21px; }"
	    "QPushButton { background-color: #00e05a; color: #04140a;"
	    "  border: none; border-radius: 12px; padding: 8px 20px;"
	    "  font-size: 22px; font-weight: bold; }"
	    "QPushButton:pressed { background-color: #00c24e; }"
	    "QPushButton#dcClose { background-color: transparent;"
	    "  color: #8d9aa7; font-size: 26px; padding: 0px; }"));

	QHBoxLayout *lay = new QHBoxLayout(frame);
	lay->setContentsMargins(18, 8, 12, 8);
	lay->setSpacing(10);

	_dcLabel = new QLabel(QString::fromUtf8("连接已断开"), frame);
	QPushButton *btnReconnect = new QPushButton(QString::fromUtf8("重连"), frame);
	btnReconnect->setFocusPolicy(Qt::NoFocus);
	btnReconnect->setMinimumHeight(38);
	QPushButton *btnClose = new QPushButton(QString::fromUtf8("×"), frame);
	btnClose->setObjectName(QString("dcClose"));
	btnClose->setFocusPolicy(Qt::NoFocus);
	btnClose->setFixedSize(38, 38);

	lay->addWidget(_dcLabel, 1);
	lay->addWidget(btnReconnect, 0);
	lay->addWidget(btnClose, 0);

	connect(btnReconnect, SIGNAL(clicked()), this, SLOT(onDisconnectReconnect()));
	connect(btnClose,     SIGNAL(clicked()), this, SLOT(onDisconnectDismiss()));

	_dcBanner = frame;
	_dcBanner->hide();
}

void TerminalDisplay::layoutDisconnectBanner()
{
	if (!_dcBanner)
		return;

	int w = rect().width() - 16;
	if (w > 520) w = 520;
	if (w < 240) w = 240;
	_dcBanner->setGeometry((rect().width() - w) / 2, 10, w, 54);
}

void TerminalDisplay::showDisconnectBanner()
{
	buildDisconnectBanner();
	layoutDisconnectBanner();
	if (_dcLabel && !_lastSshHost.isEmpty())
		_dcLabel->setText(QString::fromUtf8("连接已断开：%1").arg(_lastSshHost));
	_dcBanner->show();
	_dcBanner->raise();
}

void TerminalDisplay::hideDisconnectBanner()
{
	if (_dcBanner && _dcBanner->isVisible())
		_dcBanner->hide();
}

void TerminalDisplay::onDisconnectReconnect()
{
	hideDisconnectBanner();
	if (_lastSshCmd.isEmpty())
		return;

	// Same host, same key; a stored password is armed again for the new
	// prompt by runSshConnection().
	runSshConnection(_lastSshUser, _lastSshHost, _lastSshPort,
	                 _lastSshIdentity, _lastSshPassword);
}

void TerminalDisplay::onDisconnectDismiss()
{
	hideDisconnectBanner();
	setFocus();
}

void TerminalDisplay::showSshDiagnostics()
{
	const QString log = bgshellDataPath(QString("data/ssh.log"));
	if (!QFile::exists(log))
		return;
	// Typed at the prompt on purpose: the user is looking at that spot, and the
	// lines stay in the scrollback where they can be read or copied.
	sendToShell(QByteArray(1, '\r'));
	sendToShell(QString("tail -n 30 '" + log + "'").toUtf8());
	sendToShell(QByteArray(1, '\r'));
	setFocus();
}

// ssh asks for the password on the tty, not through a helper process, so the
// answer has to come from whoever owns the pty: this widget. The prompt can
// arrive split over two reads, hence the small tail buffer.
void TerminalDisplay::onSessionOutput(const QString &text)
{
    gOutBytes += text.size();

	// --- dropped connection --------------------------------------------
	// ssh says one of these on its way out; catching it here saves the user
	// from having to spot the line in the scrollback and retype the command.
	// Only armed once an ssh session was started from this widget.
	if (!_lastSshCmd.isEmpty() && !_dcShown) {
		_dcTail += text;
		if (_dcTail.size() > 256)
			_dcTail = _dcTail.right(256);
		const QString low = _dcTail.toLower();
		const bool dropped =
			low.contains(QString("connection closed")) ||
			low.contains(QString("connection reset")) ||
			low.contains(QString("broken pipe")) ||
			low.contains(QString("disconnected from")) ||
			(low.contains(QString("connection to ")) &&
			 low.contains(QString(" closed")));
		if (dropped) {
			_dcShown = true;
			_dcTail.clear();
			showDisconnectBanner();
		}
	}

	if (_sshPendingPwd.isEmpty())
		return;

	// Authentication ended in failure.  "Permission denied" on its own does not
	// say whether the password was wrong, never sent, or drowned out by public
	// keys, so pull the tail of the ssh -v log onto the screen.
	if (!_sshDiagShown && !_lastSshCmd.isEmpty()) {
		_sshTailForDiag += text.toLower();
		if (_sshTailForDiag.size() > 256)
			_sshTailForDiag = _sshTailForDiag.right(256);
		if (_sshTailForDiag.contains(QString("permission denied"))) {
			_sshDiagShown = true;
			_sshTailForDiag.clear();
			QTimer::singleShot(500, this, SLOT(showSshDiagnostics()));
		}
	}

	_sshTail += text.toLower();
	if (_sshTail.size() > 64)
		_sshTail = _sshTail.right(64);

	if (!_sshTail.contains(QString("password")) &&
	    !_sshTail.contains(QString::fromUtf8("\u5bc6\u7801")))
		return;

	QByteArray pwd = _sshPendingPwd.toUtf8();
	pwd.append('\r');
	writeInputBytes(pwd.constData(), pwd.size());
	// A wrong password just re-prompts; allow a couple of retries and
	// only then forget it, otherwise the first typo disables the feature
	// for the rest of the session.
	_sshTail.clear();
	if (++_sshPwdTries >= 3)
		clearPendingSshPassword();
}

bool TerminalDisplay::handleImeKey(QKeyEvent* event)
{
	if (!_imeOn || !_ime)
		return false;

	// A commit empties the composition at once, but the echo of the
	// character is still a pty round trip away. Keys that auto-repeat in
	// that window (Space held down while picking a word, mostly) belong to
	// the word that was just committed, not to the shell: letting them
	// through is what produced the stray spaces and line breaks.
	if (event->isAutoRepeat() && event->key() == Qt::Key_Space &&
	    QDateTime::currentMSecsSinceEpoch() - _imeCommitMs < IME_COMMIT_GUARD_MS)
		return true;

	// A modifier pressed on its own carries no character, so there is
	// nothing for the engine to do with it - and it must not end the
	// composition either.  On the BB10 phone keyboards Alt and Shift latch:
	// the press of the modifier arrives first (with no modifier set on it),
	// the key that follows carries the modifier.  Reading that first press
	// as "a key the engine cannot use" flushed the letters typed so far to
	// the shell as plain English and dropped the candidates, so the chord
	// that was meant to pick one found nothing left to pick.
	if (imeIsModifierOnlyKey(event))
		return false;

	// Ctrl / Alt chords keep their meaning (Alt+Enter is the toggle itself),
	// so they never reach the pinyin buffer - with one exception: the Alt
	// layer of the BB10 phone keyboards *is* the number row (Alt+W is 1,
	// Alt+E is 2, Alt+R is 3, ... Alt+C is 9), and those chords are the only
	// way to reach a digit at all.  While a composition runs they pick a
	// candidate; before this the strip could only be picked by tapping it,
	// and the chord fell through to the shell as a stray digit.
	const bool altHeld  = (event->modifiers() & Qt::AltModifier) != 0;
	const bool ctrlHeld = (event->modifiers() & Qt::ControlModifier) != 0;
	int sym = 0;

	if (altHeld || ctrlHeld) {
		if (!altHeld || ctrlHeld || cjk_ime_preedit(_ime)[0] == '\0')
			return false;
		// The digit arrives either as the key text (the layout already turned
		// the chord into "1") or only as the key itself.
		const QString text = event->text();
		const int textChar = (text.size() == 1) ? (int)text.at(0).unicode() : 0;
		sym = imeAltLayerDigit(event->key(), textChar);
		if (sym < '1' || sym > '9')
			return false;          // not a digit: the chord keeps its own meaning
	}
	else {
		// The letters are kept aside as they were typed (the engine lowercases
		// its own pinyin buffer), so Enter can flush them as plain English with
		// the original case. Nothing is left to flush once the composition is
		// gone, so a stale buffer can never leak into a later word.
		if (cjk_ime_preedit(_ime)[0] == '\0')
			_imeRaw.clear();

		// While a composition runs the arrows steer the strip: left/right step the
		// highlight, up/down turn the page. Without a composition they keep their
		// normal job, so the shell still gets them.
		if (_imePanel && _imePanel->isOpen() && cjk_ime_preedit(_ime)[0] != '\0') {
			switch (event->key()) {
			case Qt::Key_Left:  _imePanel->moveHighlight(-1); event->accept(); return true;
			case Qt::Key_Right: _imePanel->moveHighlight(+1); event->accept(); return true;
			case Qt::Key_Up:    onImePageRequested(-1);       event->accept(); return true;
			case Qt::Key_Down:  onImePageRequested(+1);       event->accept(); return true;
			default: break;
			}
		}

		// Space takes the highlighted candidate (candidate 1 when nothing was
		// steered to), the way a desktop input method does.
		if (event->key() == Qt::Key_Space && cjk_ime_preedit(_ime)[0] != '\0') {
			// Take the highlighted candidate. If the strip has nothing laid out
			// (or is closed) fall back to candidate 1 instead of swallowing the
			// key - a dead Space makes people hit it again, which is exactly how
			// junk ended up in the shell.
			if (_imePanel && _imePanel->hasHighlight())
				_imePanel->commitHighlighted();
			else
				sendImeSym('1');
			_imeRaw.clear();
			_imeCommitMs = QDateTime::currentMSecsSinceEpoch();
			event->accept();
			return true;
		}

		// Enter while composing sends what was typed as plain English, exactly as
		// typed (case included) and with nothing appended: an English word then
		// needs no 中/EN toggle, and a composition can never be turned into a
		// Chinese character by accident. No newline is sent - the composition
		// ends, so a second Enter (nothing composing now) runs the line.
		if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
		    cjk_ime_preedit(_ime)[0] != '\0') {
			QByteArray raw = _imeRaw.isEmpty()
			                 ? QByteArray(cjk_ime_preedit(_ime))
			                 : _imeRaw.toUtf8();
			imeTraceBytes("ime-enter-flush", raw.constData(), raw.size());
			writeInputBytes(raw.constData(), raw.size());
			cjk_ime_reset(_ime);
			_imeRaw.clear();
			_imeCommitMs = QDateTime::currentMSecsSinceEpoch();
			refreshImePanel();
			event->accept();
			return true;
		}

		sym = imeSymForEvent(event);
	}

	// With no composition running, only a letter may start one.  Everything
	// else - Space, Backspace, Enter, digits, punctuation, Esc - belongs to the
	// application.  The engine happily reports "consumed" for those (it reads
	// them as "end of composition") while emitting no byte at all, so a TUI
	// like Claude Code never receives the key and the screen just sits there,
	// which reads as "nothing gets redrawn".  Ctrl chords never get here.
	if (cjk_ime_preedit(_ime)[0] == '\0') {
		const bool letter = (sym >= 'a' && sym <= 'z') ||
		                    (sym >= 'A' && sym <= 'Z');
		if (!letter)
			return false;
	}

	// Keep the letters as typed (case included) for the Enter flush above;
	// Backspace takes the last one back out so the flush always matches the
	// candidate strip.
	if ((sym >= 'a' && sym <= 'z') || (sym >= 'A' && sym <= 'Z')) {
		const QString typed = event->text();
		_imeRaw.append(typed.size() == 1 ? typed : QString(QChar(sym)));
	} else if (sym == 0x7f && !_imeRaw.isEmpty()) {
		_imeRaw.chop(1);
	}

	// A page key with nothing to turn is just punctuation: marking it unused
	// drops into the branch below, which sends the letters typed so far and
	// then lets the shell have the `,` itself.
	if (sym != 0 &&
	    imePageKeyHasNoPage(sym, cjk_ime_preedit(_ime)[0] != '\0',
	                         cjk_ime_candidate_page_count(_ime)))
		sym = 0;

	if (sym == 0) {
		// A key the engine cannot use (punctuation, a function key) ends the
		// composition, but the letters typed so far are not dropped with it:
		// they go out first, in the order they were typed, so "Hello!" cannot
		// lose its "Hello". The key itself then reaches the shell untouched.
		if (cjk_ime_preedit(_ime)[0] != '\0') {
			if (!_imeRaw.isEmpty()) {
				const QByteArray raw = _imeRaw.toUtf8();
				imeTraceBytes("ime-flush", raw.constData(), raw.size());
				writeInputBytes(raw.constData(), raw.size());
			}
			cjk_ime_reset(_ime);
			_imeRaw.clear();
			_imeCommitMs = QDateTime::currentMSecsSinceEpoch();
			refreshImePanel();
		}
		return false;
	}

	char out[192];
	size_t outLen = 0;
	const int r = cjk_ime_handle_key(_ime, sym, 0, 1, out, sizeof(out), &outLen);

	if (r == 2 && outLen > 0) {
		imeTraceBytes("ime-commit-key", out, (int)outLen);
		writeInputBytes(out, (int)outLen);
		_imeCommitMs = QDateTime::currentMSecsSinceEpoch();
	}
	if (cjk_ime_preedit(_ime)[0] == '\0')
		_imeRaw.clear();        // committed, cancelled, or deleted back to empty
	refreshImePanel();
	if (r == 2)
		update();               // repaint now instead of waiting for the echo

	if (r == 0)
		return false;           // engine did not use it: the shell gets the key

	event->accept();
	return true;
}

void TerminalDisplay::keyPressEvent( QKeyEvent* event )
{
//qDebug("+++%s %d keyPressEvent and key is %d, modifiers=%x", __FILE__, __LINE__, event->key(), int(event->modifiers()));

	// Typing anything means the user has moved on (usually by starting a new
	// ssh by hand), so the "连接已断开" strip has done its job.
	if (_dcBanner && _dcBanner->isVisible())
		hideDisconnectBanner();

	// Alt+Enter switches the pinyin input method (中 / EN).
	if (event->modifiers() == Qt::AltModifier &&
	    (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
		toggleImeMode();
		event->accept();
		return;
	}

	// Ctrl+Space is NOT a shortcut here any more: on a phone keyboard it is
	// far too easy to hit by accident, and one stray chord used to leave the
	// IME on for the whole session (letters swallowed as pinyin, shell looks
	// dead). It now goes to the shell like every other Ctrl chord.

	// Tab is missing from the BB10 layouts; it moved to Alt+Space now that
	// Alt+Enter belongs to the input method.
	if (event->modifiers() == Qt::AltModifier && event->key() == Qt::Key_Space) {
		char tab = 0x09;
		writeInputBytes(&tab, 1);
		event->accept();
		return;
	}

	// Term50 chord: shift+alt+<key> = Ctrl+<key> (physical keyboard)
	if (event->modifiers() == (Qt::ShiftModifier | Qt::AltModifier) &&
	    event->key() >= 0x40 && event->key() <= 0x5f) {
		char cc = (char)(event->key() - 0x40);
		writeInputBytes(&cc, 1);
		event->accept();
		return;
	}

	// --- Shift: the left one stays a plain Shift ----------------------
	// The BB10 phone keyboards (Q10/Q30/Passport/Classic) have no Ctrl key,
	// so only the RIGHT Shift lends us one. The left Shift must keep behaving
	// exactly as it always did (uppercase, and the BB10 shift/SYM workaround
	// below) - it is never allowed to turn into Ctrl.
	//
	// Right Shift is a plain modifier: down = Ctrl on, up = Ctrl off.  There
	// is no double-tap latch, so tapping it twice in a row (or tapping it
	// once by accident) sends nothing and changes nothing on screen.
	if (event->key() == Qt::Key_Shift) {
		const bool right = td_isRightShift(event);
		_lastShiftNative   = event->nativeVirtualKey();
		_lastShiftScan     = event->nativeScanCode();
		_lastShiftWasRight = right;

		if (right) {
			_ctrlHeld = true;   // hold right Shift = hold Ctrl, nothing is sent
			event->accept();
			return;
		}
	}

	// right Shift is still held: this key is Ctrl+<key>
	if (_ctrlHeld) {
		sendCtrlKey(event);
		event->accept();
		return;
	}

	// --- pinyin IME -----------------------------------------------------
	// While it is on, a-z build the pinyin buffer while 1-9, 0 and < > work
	// the candidate strip. Ctrl/Alt chords, the sticky CTRL layer and the
	// SYM grid were handled above and keep priority.
	if (_imeOn) {
		const int preNow = _ime ? (int)cjk_ime_preedit(_ime)[0] : 0;
		const bool imeUsed = handleImeKey(event);
		imeTraceKey(imeUsed ? "ime-used" : "ime-pass", event, preNow);
		if (imeUsed)
			return;
	}

	// --- SYM key: the Term50 symmenu overlay ---------------------------
	// The physical SYM key is QNX keycode 0xF0d3 (Term50 KEYCODE_BB_SYM_KEY);
	// Qt has no mapping for it, and Q10 firmware delivers a bare Escape
	// instead - accepted as a fallback, because the phones have no Escape
	// key of their own (Esc lives on the CTRL layer).
	const bool symKey = (event->nativeVirtualKey() == TD_KEYCODE_BB_SYM ||
	                     event->nativeScanCode()   == TD_KEYCODE_BB_SYM);
	const bool bareEsc = (event->key() == Qt::Key_Escape &&
	                      event->modifiers() == Qt::NoModifier &&
	                      event->text().isEmpty());

	if (_symPanel && _symPanel->isOpen()) {
		// while the grid is up it owns the keyboard: a bound letter picks a
		// symbol (Term50 keymap_lookup), SYM/Esc closes it, anything else
		// closes it and is swallowed so a stray key cannot leak into the shell.
		if (symKey || bareEsc)
			closeSymbolPanel();
		else if (CSymbolPanel::hasKey(event->key()))
			insertSymbolText(CSymbolPanel::textForKey(event->key()));
		else
			closeSymbolPanel();
		event->accept();
		return;
	}

	if (symKey || bareEsc) {
		showSymbolPanel();
		event->accept();
		return;
	}

	if (event->key() == Qt::Key_Shift){
	    if (bShiftFlag)
	        bShiftFlag = false;
	    else
	        bShiftFlag = true;
        }
	if (int(event->modifiers()) == Qt::AltModifier){
		// When single Alt was pressed we get key=1000023 and modifiers = 0, we don't need this event here
		// if then a key pressed we get key=KEY_CODE and modifiers = Qt::AltModifier
		// Alt was pressed we need to treat it differently -(
		// The table is altLayerChar() above: on these keyboards the number
		// row lives on the letter keys (Alt+W is 1, Alt+E is 2, ...) and the
		// punctuation of the layer sits next to them.
		const char c = altLayerChar(event->key());
		if (c != 0)
			writeInputBytes(&c, 1);
		return;
	}

	// Let's treat 'Soft' Ctrl+ case here. The on-screen Ctrl+ button is gone;
	// the legacy flag is kept only for the remaining call sites.
	if (bCtrlFlag){
		bCtrlFlag = false;
		char c = 0x0;
		if (event->key() < 0x60 && event->key() > 0x40){
			c = event->key() - 0x40;
			writeInputBytes(&c, 1);
		}
		return;
	}
	if (event->key() == Qt::Key_Tab){
		char c = 9;
		writeInputBytes(&c, 1);
		return;
	}
	if (event->key() == Qt::Key_Escape){
		char c = 0x1B;
		writeInputBytes(&c, 1);
		return;
	}
    bool emitKeyPressSignal = true;

    // XonXoff flow control
    if ((event->modifiers() & Qt::ControlModifier) && _flowControlWarningEnabled)
	{
		if ( event->key() == Qt::Key_S ) {
		//qDebug("%s %d keyPressEvent, output suspended", __FILE__, __LINE__);
				emit flowControlKeyPressed(true /*output suspended*/);
		}
		else if ( event->key() == Qt::Key_Q ) {
		//qDebug("%s %d keyPressEvent, output enabled", __FILE__, __LINE__);
				emit flowControlKeyPressed(false /*output enabled*/);
		}
	}

    // Shift+PageUp/PageDown on the alternate screen: the local history is
    // empty, so forward the keys the pager actually listens for instead of
    // scrolling a zero-range bar.
    if ( event->modifiers() == Qt::ShiftModifier && _screenWindow &&
         _screenWindow->screen() && _screenWindow->screen()->isAlternateScreen() &&
         ( event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown ) )
    {
        const char pgup[4]   = { 0x1b, '[', '5', '~' };
        const char pgdown[4] = { 0x1b, '[', '6', '~' };
        writeInputBytes(event->key() == Qt::Key_PageUp ? pgup : pgdown, 4);
        event->accept();
        return;
    }

    // Keyboard-based navigation
    if ( event->modifiers() == Qt::ShiftModifier )
    {
        bool update = true;

        if ( event->key() == Qt::Key_PageUp )
        {
	    //qDebug("%s %d pageup", __FILE__, __LINE__);
            _screenWindow->scrollBy( ScreenWindow::ScrollPages , -1 );
        }
        else if ( event->key() == Qt::Key_PageDown )
        {
	    //qDebug("%s %d pagedown", __FILE__, __LINE__);
            _screenWindow->scrollBy( ScreenWindow::ScrollPages , 1 );
        }
        else if ( event->key() == Qt::Key_Up )
        {
	    //qDebug("%s %d keyup", __FILE__, __LINE__);	
            _screenWindow->scrollBy( ScreenWindow::ScrollLines , -1 );
        }
        else if ( event->key() == Qt::Key_Down )
        {
	    //qDebug("%s %d keydown", __FILE__, __LINE__);	
            _screenWindow->scrollBy( ScreenWindow::ScrollLines , 1 );
        }
        else {
            update = false;
	}

        if ( update )
        {
	    //qDebug("%s %d updating", __FILE__, __LINE__);	
            _screenWindow->setTrackOutput( _screenWindow->atEndOfOutput() );
            
            updateLineProperties();
            updateImage();

            // do not send key press to terminal
            emitKeyPressSignal = false;
        }
    }
    
    _screenWindow->setTrackOutput( true );
    
    _actSel=0; // Key stroke implies a screen update, so TerminalDisplay won't
              // know where the current selection is.

    if (_hasBlinkingCursor) 
    {
      _blinkCursorTimer->start(BLINK_DELAY);
      if (_cursorBlinking)
        blinkCursorEvent();
      else
        _cursorBlinking = false;
    }

    if ( emitKeyPressSignal )
    {
        if (bShiftFlag && dtDevice == BB_PASSPORT){
            // Stack object: the old code heap-allocated the key event and
            // nobody ever deleted it, so every capital letter typed on a
            // Passport leaked one QKeyEvent.
            QKeyEvent event_caps(QEvent::KeyPress, event->key(),
                                 event->modifiers(), event->text().toUpper());
            emit keyPressedSignal(&event_caps);
        }else{
            emit keyPressedSignal(event);
        }
    }

    event->accept();
}

void TerminalDisplay::inputMethodEvent( QInputMethodEvent* event )
{
    QKeyEvent keyEvent(QEvent::KeyPress,0,Qt::NoModifier,event->commitString());
    emit keyPressedSignal(&keyEvent);

    _inputMethodData.preeditString = event->preeditString();
    update(preeditRect() | _inputMethodData.previousPreeditRect);
    
    event->accept();
}
QVariant TerminalDisplay::inputMethodQuery( Qt::InputMethodQuery query ) const
{
    const QPoint cursorPos = _screenWindow ? _screenWindow->cursorPosition() : QPoint(0,0);
    switch ( query ) 
    {
        case Qt::ImMicroFocus:
                return imageToWidget(QRect(cursorPos.x(),cursorPos.y(),1,1));
            break;
        case Qt::ImFont:
                return font();
            break;
        case Qt::ImCursorPosition:
                // return the cursor position within the current line
                return cursorPos.x();
            break;
        case Qt::ImSurroundingText:
            {
                // return the text from the current line
                // A cursor sitting on the last row, or a line whose
                // properties have not been filled in yet, used to index
                // _lineProperties[] out of bounds - the IME query is called by
                // the framework at arbitrary moments, so this has to be
                // guarded rather than assumed.
                const int cy = cursorPos.y();
                if (!_image || cy < 0 || cy >= _usedLines)
                    return QString();

                QString lineText;
                QTextStream stream(&lineText);
                PlainTextDecoder decoder;
                decoder.begin(&stream);
                const quint8 props = (cy < _lineProperties.size())
                                     ? _lineProperties.at(cy) : 0;
                decoder.decodeLine(&_image[loc(0,cy)],_usedColumns,props);
                decoder.end();
                return lineText;
            }
            break;
        case Qt::ImCurrentSelection:
                return QString();
            break;
    }

    return QVariant();
}

bool TerminalDisplay::event( QEvent *e )
{
//+++qDebug()<<"TerminalDisplay::event() type="<<e->type();
//+++fprintf(stderr, "TerminalDisplay::event() type=%d\n", e->type());
  if ( e->type() == QEvent::ShortcutOverride )
  {
    QKeyEvent* keyEvent = static_cast<QKeyEvent *>( e );

    // a check to see if keyEvent->text() is empty is used
    // to avoid intercepting the press of the modifier key on its own.
    //
    // this is important as it allows a press and release of the Alt key
    // on its own to focus the menu bar, making it possible to
    // work with the menu without using the mouse
    if ( (keyEvent->modifiers() == Qt::AltModifier) && 
         !keyEvent->text().isEmpty() )
    {
    	keyEvent->accept();
      	return true;
    }

    // Override any of the following shortcuts because
    // they are needed by the terminal
    int keyCode = keyEvent->key() | keyEvent->modifiers();
    switch ( keyCode )
    {
      // list is taken from the QLineEdit::event() code
      case Qt::Key_Tab:
      case Qt::Key_Delete:
      case Qt::Key_Home:
      case Qt::Key_End:
      case Qt::Key_Backspace:
      case Qt::Key_Left:
      case Qt::Key_Right:
        keyEvent->accept();
        return true;
    }
  }

  return QWidget::event( e );
}

void TerminalDisplay::setBellMode(int mode)
{
  _bellMode=mode;
}

void TerminalDisplay::enableBell()
{
    _allowBell = true;
}

void TerminalDisplay::bell(const QString&)
{
  if (_bellMode==NoBell) return;

  //limit the rate at which bells can occur 
  //...mainly for sound effects where rapid bells in sequence 
  //produce a horrible noise
  if ( _allowBell )
  {
    _allowBell = false;
    QTimer::singleShot(500,this,SLOT(enableBell()));
 
    if (_bellMode==SystemBeepBell) 
    {
//        KNotification::beep();
    } 
    else if (_bellMode==NotifyBell) 
    {
//        KNotification::event("BellVisible", message,QPixmap(),this);
    } 
    else if (_bellMode==VisualBell) 
    {
        swapColorTable();
        QTimer::singleShot(200,this,SLOT(swapColorTable()));
    }
  }
}

void TerminalDisplay::swapColorTable()
{
  ColorEntry color = _colorTable[1];
  _colorTable[1]=_colorTable[0];
  _colorTable[0]= color;
  _colorsInverted = !_colorsInverted;
  update();
}

void TerminalDisplay::clearImage()
{
  // We initialize _image[_imageSize] too. See makeImage()
  for (int i = 0; i <= _imageSize; i++)
  {
    _image[i].character = ' ';
    _image[i].foregroundColor = CharacterColor(COLOR_SPACE_DEFAULT,
                                               DEFAULT_FORE_COLOR);
    _image[i].backgroundColor = CharacterColor(COLOR_SPACE_DEFAULT,
                                               DEFAULT_BACK_COLOR);
    _image[i].rendition = DEFAULT_RENDITION;
  }
}

void TerminalDisplay::calcGeometry()
{
  _scrollBar->resize(QApplication::style()->pixelMetric(QStyle::PM_ScrollBarExtent),
                    contentsRect().height());
  switch(_scrollbarLocation)
  {
    case NoScrollBar :
     _leftMargin = DEFAULT_LEFT_MARGIN;
     _contentWidth = contentsRect().width() - 2 * DEFAULT_LEFT_MARGIN;
     break;
    case ScrollBarLeft :
     _leftMargin = DEFAULT_LEFT_MARGIN + _scrollBar->width();
     _contentWidth = contentsRect().width() - 2 * DEFAULT_LEFT_MARGIN - _scrollBar->width();
     _scrollBar->move(contentsRect().topLeft());
     break;
    case ScrollBarRight:
     _leftMargin = DEFAULT_LEFT_MARGIN;
     _contentWidth = contentsRect().width()  - 2 * DEFAULT_LEFT_MARGIN - _scrollBar->width();
     _scrollBar->move(contentsRect().topRight() - QPoint(_scrollBar->width()-1,0));
     break;
  }

  _topMargin = DEFAULT_TOP_MARGIN;
  _contentHeight = contentsRect().height() - 2 * DEFAULT_TOP_MARGIN + /* mysterious */ 1
                   - _bottomReserve - DEFAULT_BOTTOM_PAD;
  if (_contentHeight < _fontHeight)
     _contentHeight = _fontHeight;   // never collapse below a single row

  if (!_isFixedSize)
  {
     // ensure that display is always at least one column wide
     _columns = qMax(1,_contentWidth / _fontWidth);
     _usedColumns = qMin(_usedColumns,_columns);
     
     // ensure that display is always at least one line high
     _lines = qMax(1,_contentHeight / _fontHeight);
     _usedLines = qMin(_usedLines,_lines);
  }
}

void TerminalDisplay::makeImage()
{
//qDebug("%s %d makeImage", __FILE__, __LINE__);
  calcGeometry();

  // confirm that array will be of non-zero size, since the painting code 
  // assumes a non-zero array length
  Q_ASSERT( _lines > 0 && _columns > 0 );
  Q_ASSERT( _usedLines <= _lines && _usedColumns <= _columns );

  _imageSize=_lines*_columns;
  
  // We over-commit one character so that we can be more relaxed in dealing with
  // certain boundary conditions: _image[_imageSize] is a valid but unused position
  _image = new Character[_imageSize+1];

  // Same size as _image: the reference copy that paintEvent() compares row by
  // row to decide what actually has to be repainted.
  delete[] _snapshot;
  _snapshot = new Character[_imageSize+1];
  memset(_snapshot, 0, (_imageSize+1) * sizeof(Character));
  _snapshotValid = false;

  clearImage();
}

// calculate the needed size
void TerminalDisplay::setSize(int columns, int lines)
{
  //FIXME - Not quite correct, a small amount of additional space
  // will be used for margins, the scrollbar etc.
  // we need to allow for this so that '_size' does allow
  // enough room for the specified number of columns and lines to fit

  QSize newSize = QSize( columns * _fontWidth  ,
				 lines * _fontHeight   );

  if ( newSize != size() )
  {
    _size = newSize;
    updateGeometry();
  }
}

void TerminalDisplay::setFixedSize(int cols, int lins)
{
  _isFixedSize = true;
  
  //ensure that display is at least one line by one column in size
  _columns = qMax(1,cols);
  _lines = qMax(1,lins);
  _usedColumns = qMin(_usedColumns,_columns);
  _usedLines = qMin(_usedLines,_lines);

  if (_image)
  {
     delete[] _image;
  delete[] _snapshot;
     makeImage();
  }
  setSize(cols, lins);
  QWidget::setFixedSize(_size);
}

QSize TerminalDisplay::sizeHint() const
{
  return _size;
}


/* --------------------------------------------------------------------- */
/*                                                                       */
/* Drag & Drop                                                           */
/*                                                                       */
/* --------------------------------------------------------------------- */

void TerminalDisplay::dragEnterEvent(QDragEnterEvent* event)
{
  if (event->mimeData()->hasFormat("text/plain"))
      event->acceptProposedAction();
}

void TerminalDisplay::dropEvent(QDropEvent* event)
{
//  KUrl::List urls = KUrl::List::fromMimeData(event->mimeData());

  QString dropText;
/*  if (!urls.isEmpty()) 
  {
    for ( int i = 0 ; i < urls.count() ; i++ ) 
    {
        KUrl url = KIO::NetAccess::mostLocalUrl( urls[i] , 0 );
        QString urlText;

        if (url.isLocalFile())
            urlText = url.path(); 
        else
            urlText = url.url();
    
        // in future it may be useful to be able to insert file names with drag-and-drop
        // without quoting them (this only affects paths with spaces in) 
        urlText = KShell::quoteArg(urlText);
      
        dropText += urlText;

        if ( i != urls.count()-1 ) 
            dropText += ' ';
    }
  }
  else 
  {
    dropText = event->mimeData()->text();
  }
*/
  if(event->mimeData()->hasFormat("text/plain")) 
  {
    emit sendStringToEmu(dropText.toLocal8Bit());
  }
}

void TerminalDisplay::doDrag()
{
  dragInfo.state = diDragging;
  dragInfo.dragObject = new QDrag(this);
  QMimeData *mimeData = new QMimeData;
  mimeData->setText(QApplication::clipboard()->text(QClipboard::Selection));
  dragInfo.dragObject->setMimeData(mimeData);
  dragInfo.dragObject->start(Qt::CopyAction);
  // Don't delete the QTextDrag object.  Qt will delete it when it's done with it.
}

void TerminalDisplay::outputSuspended(bool suspended)
{
	// The stock Konsole label ("Output has been suspended by pressing Ctrl+S")
	// was added to the grid layout, which pins it to cell (0,0) - i.e. exactly
	// on top of the first row of output - and it filled with the Base palette
	// role, a light rectangle on a dark terminal.  Keep the warning (a silent
	// stop is worse than a visible one) but float it as a themed strip under
	// the top edge instead of nailing it to the corner.
	if (!_outputSuspendedLabel)
	{
		_outputSuspendedLabel = new QLabel(this);
		_outputSuspendedLabel->setText(QString::fromUtf8(
		    "输出已暂停 · 按 Ctrl+Q 继续"));
		_outputSuspendedLabel->setAlignment(Qt::AlignCenter);
		_outputSuspendedLabel->setMargin(8);
		_outputSuspendedLabel->setFont(UiTheme::uiFont(15));
		_outputSuspendedLabel->setStyleSheet(QString(
		    "QLabel { background: %1; color: %2; border: 1px solid %3;"
		    " border-radius: 8px; padding: 0 12px; }")
		    .arg(UiTheme::hex(UiTheme::Surface),
		         UiTheme::hex(UiTheme::Text),
		         UiTheme::hex(UiTheme::Border)));
		_outputSuspendedLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
		_outputSuspendedLabel->setVisible(false);
	}

	_outputSuspendedLabel->setVisible(suspended);

	if (suspended) {
		_outputSuspendedLabel->adjustSize();
		// centred, 8px below the top edge: it may cover a character or two,
		// but it no longer owns the corner on every repaint
		_outputSuspendedLabel->move((width() - _outputSuspendedLabel->width()) / 2, 8);
		_outputSuspendedLabel->raise();
	}
}

uint TerminalDisplay::lineSpacing() const
{
  return _lineSpacing;
}

void TerminalDisplay::setLineSpacing(uint i)
{
  _lineSpacing = i;
  setVTFont(font()); // Trigger an update.
}

//#include "moc_TerminalDisplay.cpp"

// Releases the Ctrl state lent to us by the right Shift key (keyPressEvent)
void TerminalDisplay::keyReleaseEvent( QKeyEvent* event )
{
	if (event->key() == Qt::Key_Shift) {
		if (td_isRightShift(event)) {
			_ctrlHeld = false;
			event->accept();
			return;
		}
		if (!(event->modifiers() & Qt::ShiftModifier))
			_ctrlHeld = false;
	}
	QWidget::keyReleaseEvent(event);
}

// The Ctrl lent by the right Shift must not outlive the keyboard focus.  If the
// matching release is swallowed - a dialog opens on top, the app is switched
// away, the platform drops the key-up - _ctrlHeld would stay true and every
// later keystroke would silently turn into Ctrl+<key>, which looks exactly
// like a stuck terminal.
void TerminalDisplay::focusOutEvent(QFocusEvent* event)
{
	_ctrlHeld = false;
	QWidget::focusOutEvent(event);
}

/* ------------------------------------------------------------------------- */
/*                            Finger gestures                                */
/* ------------------------------------------------------------------------- */

// Kept apart from the mouse handlers on purpose: the platform still delivers
// mouse events for a stylus or a paired mouse, and those paths must keep
// working exactly as before.

void TerminalDisplay::touchEvent(QTouchEvent *ev)
{
	if (!_screenWindow) {
		ev->ignore();
		return;
	}

	if (!_tsLongTimer) {
		_tsLongTimer = new QTimer(this);
		_tsLongTimer->setSingleShot(true);
		connect(_tsLongTimer, SIGNAL(timeout()), this, SLOT(onTouchLongPress()));
	}

	const QList<QTouchEvent::TouchPoint> pts = ev->touchPoints();

	// Only the points that are still down matter; a lifted finger shows up
	// as TouchPointReleased and must not be counted for the pinch distance.
	int n = 0;
	QPointF p0, p1;
	for (int i = 0; i < pts.size(); ++i) {
		if (pts.at(i).state() == Qt::TouchPointReleased)
			continue;
		if (n == 0)      p0 = pts.at(i).pos();
		else if (n == 1) p1 = pts.at(i).pos();
		++n;
	}

	if (n >= 2) {
		// Two fingers: pinch to change the font size, or a straight
		// up/down drag to walk through the scrollback.
		_tsLongTimer->stop();
		_tsTouching = true;
		_tsLastTapMs = 0;
		_tsMode = 2;

		qreal d = QLineF(p0, p1).length();
		qreal y = (p0.y() + p1.y()) / 2.0;

		if (_tsTwoMode == 0 && _tsPinchBase <= 0) {
			_tsPinchBase = d;
			_tsPinchPx = (mainWindow && mainWindow->nFontSize > 0)
			             ? mainWindow->nFontSize : 22;
			_tsPinchCur = _tsPinchPx;
			_tsBaseY = y;
			_tsLastY = y;
			_tsScrollAcc = 0;
			ev->accept();
			return;
		}

		if (_tsTwoMode == 0) {
			// Decide once, then stick to it, so a pinch never turns into
			// a scroll halfway through.
			if (_tsPinchBase > 1 && qAbs(d / _tsPinchBase - 1.0) > 0.08)
				_tsTwoMode = 2;
			else if (qAbs(y - _tsBaseY) > 24.0)
				_tsTwoMode = 1;
		}

		if (_tsTwoMode == 2) {
			if (_tsPinchBase > 1) {
				int px = qRound(_tsPinchPx * (d / _tsPinchBase));
				if (px < 10) px = 10;
				if (px > 60) px = 60;
				if (px != _tsPinchCur) {
					_tsPinchCur = px;
					applyFontPixelSize(px);
				}
			}
		} else if (_tsTwoMode == 1) {
			qreal step = (_fontHeight > 4) ? _fontHeight : 20;
			_tsScrollAcc += (_tsLastY - y);      // finger up => scroll forward
			int lines = (int)(_tsScrollAcc / step);
			if (lines != 0) {
				_tsScrollAcc -= lines * step;
				if (!scrollAlternateScreen(lines))
					_scrollBar->setValue(_scrollBar->value() + lines);
			}
		}

		_tsLastY = y;
		ev->accept();
		return;
	}

	if (n == 1) {
		if (ev->type() == QEvent::TouchBegin) {
			_tsMode = 1;
			_tsMoved = false;
			_tsLongFired = false;
			_tsLongStage = 0;
			_tsMenuShown = false;
			_tsScrolling = false;
			_tsTouching = true;
			_tsTwoMode = 0;
			_tsPinchBase = 0;
			_tsScrollAcc = 0;
			_tsStart = p0.toPoint();
			_tsDragLastY = p0.y();
			// 700 ms, not 450: a finger that rests for a moment before
			// dragging must still scroll instead of lighting up a line.
			_tsLongTimer->start(kHoldLineMs);
			ev->accept();
			return;
		}

		if (ev->type() == QEvent::TouchUpdate) {
			QPoint now = p0.toPoint();
			if (!_tsMoved && (now - _tsStart).manhattanLength() > 12) {
				_tsMoved = true;
				_tsLongTimer->stop();
				if (!_tsLongFired) {
					// Plain one-finger drag: walk through the scrollback.
					// Decided here, once, so the rest of the drag cannot
					// turn into a selection halfway down the screen.
					_tsScrolling = true;
					_tsScrollAcc = 0;
					_tsDragLastY = _tsStart.y();
					if (_screenWindow) {
						_screenWindow->clearSelection();
						_actSel = 0;
					}
					update();
				}
			}

			if (_tsLongFired && _tsMoved) {
				// Dragging after the long press grows the selection instead
				// of scrolling, which is the usual "select some text" gesture.
				extendTouchSelection(now);
			}
			// No single-finger scrolling here: on BB10 the finger moves
			// arrive as mouse events and are scrolled by mouseMoveEvent().
			// Handling them twice would scroll at double speed.
			ev->accept();
			return;
		}

		ev->accept();
		return;
	}

	// Everything lifted.
	if (ev->type() == QEvent::TouchEnd) {
		_tsLongTimer->stop();
		_tsTouching = false;
		if (_tsMode == 1 && !_tsMoved && !_tsLongFired && ev->type() == QEvent::TouchEnd) {
			// A tap: the first one only focuses, the second one selects the
			// word under it. 400 ms and a generous slop, roughly what the
			// platform itself uses for a double tap.
			qint64 ms = QDateTime::currentMSecsSinceEpoch();
			bool pair = (_tsLastTapMs > 0) && (ms - _tsLastTapMs <= 400)
			            && ((_tsStart - _tsLastTapPos).manhattanLength() <= 48);
			if (pair) {
				_tsLastTapMs = 0;
				selectWordAt(_tsStart);
			}
			else {
				_tsLastTapMs = ms;
				_tsLastTapPos = _tsStart;
				setFocus();      // a plain tap just brings the keyboard focus back
			}
		}

		// The menu opens when the finger goes up, not while it is still
		// down: a menu popped under a pressed finger would take that
		// release as a click on its first entry.
		if (_tsMode == 1 && _tsLongFired && !_tsMenuShown) {
			QPoint at = _tsStart;
			_tsMoved = false;
			_tsLongFired = false;
			showTouchMenu(at);
		}

		_tsMode = 0;
		_tsTwoMode = 0;
		_tsPinchBase = 0;
		_tsScrolling = false;

		ev->accept();
		return;
	}

	ev->ignore();
}

void TerminalDisplay::onTouchLongPress()
{
	// Two stages, so the finger never has to guess how long to stay down.
	// First the line under it lights up - that is the acknowledgement that
	// the press has been taken. kHoldMenuMs later the menu opens by itself,
	// without waiting for the finger to lift.
	if (!_screenWindow || _tsMoved || _tsScrolling)
		return;

	int line = 0, column = 0;
	getCharacterPosition(_tsStart, line, column);
	if (line < 0 || line >= _lines)
		return;

	if (_tsLongStage == 0) {
		_tsLongStage = 1;
		_tsLongFired = true;
		int absLine = -1;
		selectLineAt(_tsStart, &absLine);
		update();
		if (_tsLongTimer)
			_tsLongTimer->start(kHoldMenuMs);
		return;
	}

	// Stage two: open the menu now. It is placed a finger-height away so
	// the release that follows cannot land on its first entry.
	_tsLongStage = 2;
	_tsMenuShown = true;
	QPoint at = _tsStart;
	int dy = (_fontHeight > 4) ? _fontHeight * 3 : 48;
	at.setY(at.y() - dy);
	if (at.y() < 8)
		at.setY(_tsStart.y() + dy);
	tsTrace("hold-menu", at.y(), 0);
	showTouchMenu(at);
	update();
}

void TerminalDisplay::selectLineAt(const QPoint& pos, int* absLine)
{
	*absLine = -1;
	if (!_screenWindow)
		return;

	int line = 0, column = 0;
	getCharacterPosition(pos, line, column);
	if (line < 0 || line >= _lines)
		return;

	int abs = line;
	_screenWindow->setSelectionStart(0, abs, false);
	_screenWindow->setSelectionEnd(_columns - 1, abs);
	_actSel = 2;   // draw the highlight: this is the "hold taken" feedback
	*absLine = abs;
}

void TerminalDisplay::extendTouchSelection(const QPoint& pos)
{
	if (!_screenWindow)
		return;

	int line = 0, column = 0;
	getCharacterPosition(pos, line, column);
	if (line < 0) line = 0;
	if (line >= _lines) line = _lines - 1;
	if (column < 0) column = 0;
	if (column >= _columns) column = _columns - 1;

	int sLine = 0, sColumn = 0;
	getCharacterPosition(_tsStart, sLine, sColumn);
	if (sLine < 0) sLine = 0;
	if (sLine >= _lines) sLine = _lines - 1;
	if (sColumn < 0) sColumn = 0;
	if (sColumn >= _columns) sColumn = _columns - 1;

	// setSelectionStart/End take window-relative lines and add the current
	// scroll position themselves, so no _scrollBar->value() here.
	_screenWindow->setSelectionStart(sColumn, sLine, false);
	_screenWindow->setSelectionEnd(column, line);
	_actSel = 2;
	update();
}

// Selects the word under widgetPoint. Shared by the double-click handler and
// the double-tap gesture: the platform does not always turn two quick taps
// into a real double click event, so the gesture side needs its own entry.
void TerminalDisplay::selectWordAt(const QPoint& widgetPoint)
{
	if (!_screenWindow || !_image)
		return;

	int charLine = 0, charColumn = 0;
	getCharacterPosition(widgetPoint, charLine, charColumn);

	QPoint bgnSel(charColumn, charLine);
	QPoint endSel = bgnSel;
	int i = loc(bgnSel.x(), bgnSel.y());
	if (i < 0 || i >= _lines * _columns)
		return;

	_screenWindow->clearSelection();
	_iPntSel = bgnSel;
	_iPntSel.ry() += _scrollBar->value();
	_wordSelectionMode = true;

	int selClass = charClass(_image[i].character);

	// walk to the start of the word
	int x = bgnSel.x();
	while (i > 0
	       && ((x > 0) || (bgnSel.y() > 0 && (_lineProperties[bgnSel.y() - 1] & LINE_WRAPPED)))
	       && charClass(_image[i - 1].character) == selClass) {
		i--;
		if (x > 0) x--;
		else { x = _usedColumns - 1; bgnSel.ry()--; }
	}

	bgnSel.setX(x);
	_screenWindow->setSelectionStart(bgnSel.x(), bgnSel.y(), false);

	// and from there to the end
	i = loc(endSel.x(), endSel.y());
	x = endSel.x();
	while (i + 1 < _lines * _columns
	       && ((x < _usedColumns - 1) || (endSel.y() < _usedLines - 1 && (_lineProperties[endSel.y()] & LINE_WRAPPED)))
	       && charClass(_image[i + 1].character) == selClass) {
		i++;
		if (x < _usedColumns - 1) x++;
		else { x = 0; endSel.ry()++; }
	}

	endSel.setX(x);

	// in word mode do not swallow the @ that ends an address
	if (QChar(_image[i].character) == QLatin1Char('@') && (endSel.x() - bgnSel.x()) > 0)
		endSel.setX(x - 1);

	_actSel = 2; // inside a selection

	_screenWindow->setSelectionEnd(endSel.x(), endSel.y());
	setSelection(_screenWindow->selectedText(_preserveLineBreaks));
	update();
}

void TerminalDisplay::showTouchMenu(const QPoint& pos)
{
	QMenu menu(this);
	QAction *aCopyLine = menu.addAction(QString::fromUtf8("复制本行"));
	QAction *aCopyText = menu.addAction(QString::fromUtf8("复制选中文字"));
	QAction *aCopyScreen = menu.addAction(QString::fromUtf8("复制可见屏幕"));
	menu.addSeparator();
	QAction *aPaste = menu.addAction(QString::fromUtf8("粘贴"));

	QAction *chosen = menu.exec(mapToGlobal(pos));

	if (chosen == aCopyLine) {
		int abs = -1;
		selectLineAt(_tsStart, &abs);   // re-select: a drag may have widened it
		if (abs >= 0)
			copySelectionToClipboard();
		return;
	}
	if (chosen == aCopyText  ) { copySelectionToClipboard(); return; }
	if (chosen == aCopyScreen) {
		_screenWindow->setSelectionStart(0, 0, false);
		_screenWindow->setSelectionEnd(_columns - 1, _lines - 1);
		copySelectionToClipboard();
		return;
	}

	// Cancelled, or paste: either way the highlight goes away.
	if (_screenWindow)
		_screenWindow->clearSelection();
	update();

	if (chosen == aPaste)
		pasteClipboard();
}

void TerminalDisplay::copySelectionToClipboard()
{
	if (!_screenWindow)
		return;

	QString text = _screenWindow->selectedText(true);

	// The screen is padded with blanks; pasting those would look like
	// trailing garbage in an editor.
	QStringList out;
	QStringList lines = text.split(QLatin1Char('\n'));
	for (int i = 0; i < lines.size(); ++i) {
		QString l = lines.at(i);
		while (l.endsWith(QLatin1Char(' ')) || l.endsWith(QLatin1Char('\t')))
			l.chop(1);
		out << l;
	}
	while (!out.isEmpty() && out.last().isEmpty())
		out.removeLast();

	QApplication::clipboard()->setText(out.join(QString(QLatin1String("\n"))));

	_screenWindow->clearSelection();
	update();
}
