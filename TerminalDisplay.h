/*
    Copyright (C) 2007 by Robert Knight <robertknight@gmail.com>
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

#ifndef TERMINALDISPLAY_H
#define TERMINALDISPLAY_H

// Qt
#include <QtGui/QColor>
#include <QtCore/QByteArray>
#include <QtCore/QPointer>
#include <QtGui/QWidget>

// Konsole
#include "Filter.h"
#include "Character.h"
#include "ColorTables.h"
#include "cjk_ime.h"   // Term50 pinyin engine (C)

class QDrag;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class CSymbolPanel;
class CImePanel;
class CKeyBar;
class CCommandPanel;
class QTimer;
class QEvent;
class QFrame;
class QGridLayout;
class QKeyEvent;
class QScrollBar;
class QTouchEvent;
class QShowEvent;
class QHideEvent;
class QWidget;

// Global (not in namespace Konsole): the tab's session object lives in the
// application layer, next to QTermWidget.
class CShellSession;
//class KMenu;

namespace Konsole
{

extern unsigned short vt100_graphics[32];

class ScreenWindow;

/**
 * A widget which displays output from a terminal emulation and sends input keypresses and mouse activity
 * to the terminal.
 *
 * When the terminal emulation receives new output from the program running in the terminal, 
 * it will update the display by calling updateImage().
 *
 * TODO More documentation
 */
class TerminalDisplay : public QWidget
{
   Q_OBJECT

public:
    /** Constructs a new terminal display widget with the specified parent. */
    TerminalDisplay(QWidget *parent=0);
    virtual ~TerminalDisplay();

    /** Point this display at the pty its tab owns.
     *
     *  Everything the user types (keys, pastes, IME, the SYM panel and the
     *  meta layer) is written through this session.  The previous scheme used
     *  one global "active fd", so a key event that was already queued when the
     *  user switched tabs could be delivered to the shell of the tab that just
     *  became visible. */
    void setInputSession(CShellSession *session) { _inputSession = session; }

    /** Returns the terminal color palette used by the display. */
    const ColorEntry* colorTable() const;
    /** Sets the terminal color palette used by the display. */
    void setColorTable(const ColorEntry table[]);
    /**
     * Sets the seed used to generate random colors for the display
     * (in color schemes that support them).
     */
    void setRandomSeed(uint seed);
    /**
     * Returns the seed used to generate random colors for the display
     * (in color schemes that support them).
     */
    uint randomSeed() const;

    /** Sets the opacity of the terminal display. */
    void setOpacity(qreal opacity);

    /** 
     * This enum describes the location where the scroll bar is positioned in the display widget.
     */
    enum ScrollBarPosition 
    { 
        /** Do not show the scroll bar. */
        NoScrollBar=0, 
        /** Show the scroll bar on the left side of the display. */
        ScrollBarLeft=1, 
        /** Show the scroll bar on the right side of the display. */
        ScrollBarRight=2 
    };
    /** 
     * Specifies whether the terminal display has a vertical scroll bar, and if so whether it
     * is shown on the left or right side of the display.
     */
    void setScrollBarPosition(ScrollBarPosition position);

    /** 
     * Sets the current position and range of the display's scroll bar.
     *
     * @param cursor The position of the scroll bar's thumb.
     * @param lines The maximum value of the scroll bar.
     */
    void setScroll(int cursor, int lines);

    /** 
     * Returns the display's filter chain.  When the image for the display is updated,
     * the text is passed through each filter in the chain.  Each filter can define
     * hotspots which correspond to certain strings (such as URLs or particular words).
     * Depending on the type of the hotspots created by the filter ( returned by Filter::Hotspot::type() )
     * the view will draw visual cues such as underlines on mouse-over for links or translucent
     * rectangles for markers.
     *
     * To add a new filter to the view, call:
     *      viewWidget->filterChain()->addFilter( filterObject );
     */
    FilterChain* filterChain() const;

    /** 
     * Updates the filters in the display's filter chain.  This will cause
     * the hotspots to be updated to match the current image.
     *
     * WARNING:  This function can be expensive depending on the 
     * image size and number of filters in the filterChain()
     *
     * TODO - This API does not really allow efficient usage.  Revise it so
     * that the processing can be done in a better way.
     *
     * eg:
     *      - Area of interest may be known ( eg. mouse cursor hovering
     *      over an area )
     */  
    void processFilters();

    /** 
     * Returns a list of menu actions created by the filters for the content
     * at the given @p position.
     */
    QList<QAction*> filterActions(const QPoint& position);

    /** Returns true if the cursor is set to blink or false otherwise. */
    bool blinkingCursor() { return _hasBlinkingCursor; }
    /** Specifies whether or not the cursor blinks. */
    void setBlinkingCursor(bool blink);

    void setCtrlDrag(bool enable) { _ctrlDrag=enable; }
    bool ctrlDrag() { return _ctrlDrag; }

	/** 
     *  This enum describes the methods for selecting text when
 	 *  the user triple-clicks within the display. 
 	 */
	enum TripleClickMode
	{
		/** Select the whole line underneath the cursor. */
		SelectWholeLine,
		/** Select from the current cursor position to the end of the line. */
		SelectForwardsFromCursor
	};
    /** Sets how the text is selected when the user triple clicks within the display. */	
    void setTripleClickMode(TripleClickMode mode) { _tripleClickMode = mode; }
	/** See setTripleClickSelectionMode() */
    TripleClickMode tripleClickMode() { return _tripleClickMode; }

    void setLineSpacing(uint);
    uint lineSpacing() const;

    void emitSelection(bool useXselection,bool appendReturn);

    /**
     * This enum describes the available shapes for the keyboard cursor.
     * See setKeyboardCursorShape()
     */
    enum KeyboardCursorShape
    {
        /** A rectangular block which covers the entire area of the cursor character. */
        BlockCursor,
        /** 
         * A single flat line which occupies the space at the bottom of the cursor
         * character's area.
         */
        UnderlineCursor,
        /** 
         * An cursor shaped like the capital letter 'I', similar to the IBeam 
         * cursor used in Qt/KDE text editors.
         */
        IBeamCursor
    };
    /** 
     * Sets the shape of the keyboard cursor.  This is the cursor drawn   
     * at the position in the terminal where keyboard input will appear.
     *
     * In addition the terminal display widget also has a cursor for 
     * the mouse pointer, which can be set using the QWidget::setCursor()
     * method.
     *
     * Defaults to BlockCursor
     */
    void setKeyboardCursorShape(KeyboardCursorShape shape);
    /**
     * Returns the shape of the keyboard cursor.  See setKeyboardCursorShape()
     */
    KeyboardCursorShape keyboardCursorShape() const;

    /**
     * Sets the color used to draw the keyboard cursor.  
     *
     * The keyboard cursor defaults to using the foreground color of the character
     * underneath it.
     *
     * @param useForegroundColor If true, the cursor color will change to match
     * the foreground color of the character underneath it as it is moved, in this
     * case, the @p color parameter is ignored and the color of the character
     * under the cursor is inverted to ensure that it is still readable.
     * @param color The color to use to draw the cursor.  This is only taken into
     * account if @p useForegroundColor is false.
     */
    void setKeyboardCursorColor(bool useForegroundColor , const QColor& color);

    /** 
     * Returns the color of the keyboard cursor, or an invalid color if the keyboard
     * cursor color is set to change according to the foreground color of the character
     * underneath it. 
     */
    QColor keyboardCursorColor() const;

    /**
     * Returns the number of lines of text which can be displayed in the widget.
     *
     * This will depend upon the height of the widget and the current font.
     * See fontHeight()
     */
    int  lines()   { return _lines;   }
    /**
     * Returns the number of characters of text which can be displayed on
     * each line in the widget.
     *
     * This will depend upon the width of the widget and the current font.
     * See fontWidth()
     */
    int  columns() { return _columns; }

    /**
     * Returns the height of the characters in the font used to draw the text in the display.
     */
    int  fontHeight()   { return _fontHeight;   }
    /**
     * Returns the width of the characters in the display.  
     * This assumes the use of a fixed-width font.
     */
    int  fontWidth()    { return _fontWidth; }

    void setSize(int cols, int lins);
    void setFixedSize(int cols, int lins);
    
    // reimplemented
    QSize sizeHint() const;

    /**
     * Sets which characters, in addition to letters and numbers, 
     * are regarded as being part of a word for the purposes
     * of selecting words in the display by double clicking on them.
     *
     * The word boundaries occur at the first and last characters which
     * are either a letter, number, or a character in @p wc
     *
     * @param wc An array of characters which are to be considered parts
     * of a word ( in addition to letters and numbers ).
     */
    void setWordCharacters(const QString& wc);
    /** 
     * Returns the characters which are considered part of a word for the 
     * purpose of selecting words in the display with the mouse.
     *
     * @see setWordCharacters()
     */
    QString wordCharacters() { return _wordCharacters; }

    /** 
     * Sets the type of effect used to alert the user when a 'bell' occurs in the 
     * terminal session.
     *
     * The terminal session can trigger the bell effect by calling bell() with
     * the alert message.
     */
    void setBellMode(int mode);
    /** 
     * Returns the type of effect used to alert the user when a 'bell' occurs in
     * the terminal session.
     * 
     * See setBellMode()
     */
    int bellMode() { return _bellMode; }

    /**
     * This enum describes the different types of sounds and visual effects which
     * can be used to alert the user when a 'bell' occurs in the terminal
     * session.
     */
    enum BellMode
    { 
        /** A system beep. */
        SystemBeepBell=0, 
        /** 
         * KDE notification.  This may play a sound, show a passive popup
         * or perform some other action depending on the user's settings.
         */
        NotifyBell=1, 
        /** A silent, visual bell (eg. inverting the display's colors briefly) */
        VisualBell=2, 
        /** No bell effects */
        NoBell=3 
    };

    void setSelection(const QString &t);

    /** 
     * Reimplemented.  Has no effect.  Use setVTFont() to change the font
     * used to draw characters in the display.
     */
    virtual void setFont(const QFont &);

    /** Returns the font used to draw characters in the display */
    QFont getVTFont() { return font(); }

    /** 
     * Sets the font used to draw the display.  Has no effect if @p font
     * is larger than the size of the display itself.    
     */
    void setVTFont(const QFont& font);

    // --- Term50-style key layer (ported) --------------------------------
    // Double-tapping the physical Right arrow (<= 500 ms) arms a sticky
    // layer: letters fire the Term50 metamode actions and every other key
    // becomes Ctrl+<key>, replacing the removed on-screen soft-key bar.
    // A single tap still sends cursor-right, so the arrow keys keep working.
    void setMetaLayer(bool on);
    bool metaLayerArmed() const { return _metaArmed; }
    void applyFontPixelSize(int px);
    void showBindingHelp();

    // Term50 symmenu overlay: opened by the physical SYM key, closes on
    // SYM/Esc or after a symbol was picked (tap or letter key).
    void showSymbolPanel();
    void closeSymbolPanel();
    void insertSymbolText(const QString &text);

    // Pinyin input method. Alt+Enter switches 中文/EN (the physical BB10
    // keyboards have no key for it); letters build a pinyin buffer and the
    // candidates are drawn by CImePanel along the bottom edge. The composed
    // UTF-8 goes straight into the pty, no platform IME involved.
    void setImeMode(bool on);
    void toggleImeMode();
    bool imeMode() const { return _imeOn; }

    // The custom key strip: one tap types a byte sequence the BB10 keyboard
    // has no key for (Esc, Ctrl-C, arrows, or a whole command line).
    void setKeyBarEnabled(bool on);
    bool keyBarEnabled() const { return _keyBarOn; }
    void reloadKeyBar();          // after the item list was edited
    bool handleImeKey(QKeyEvent* event);   // true when the key was consumed
    void refreshImePanel();
    void closeImePanel();
    void sendImeSym(int sym);               // feed one key to the engine

    // Keeps `px` pixels free under the last row (the IME strip lives there).
    // Recomputes rows/columns, so the shell gets a SIGWINCH - same thing the
    // on-screen keyboard does when it slides over the window.
    void setBottomReserve(int px);
    int  bottomReserve() const { return _bottomReserve; }

    // Trackpad of a Q20 / Q10 / Q5 / Classic. Returns true when the candidate
    // strip took the movement (or the click), so the caller sends no arrow key
    // to the shell instead.
    bool imeTrackpadStep(int dx, int dy);
    bool imeTrackpadClick();

    // Quick commands / saved SSH hosts.  The panel is a sheet over this
    // terminal; commands and the ssh command line are written straight
    // into the pty, so they behave exactly like typing (editable, shell
    // history, ...).  The sheet dismisses itself once a row is run, so
    // the output is on screen at once.
    void toggleCommandPanel();
    void sendToShell(const QByteArray &bytes);

    /**
     * Specified whether anti-aliasing of text in the terminal display
     * is enabled or not.  Defaults to enabled.
     */
    static void setAntialias( bool antialias ) { _antialiasText = antialias; }
    /** 
     * Returns true if anti-aliasing of text in the terminal is enabled.
     */
    static bool antialias()                 { return _antialiasText;   }
    
    /**
     * Sets whether or not the current height and width of the 
     * terminal in lines and columns is displayed whilst the widget
     * is being resized.
     */
    void setTerminalSizeHint(bool on) { _terminalSizeHint=on; }
    /** 
     * Returns whether or not the current height and width of
     * the terminal in lines and columns is displayed whilst the widget
     * is being resized.
     */
    bool terminalSizeHint() { return _terminalSizeHint; }
    /** 
     * Sets whether the terminal size display is shown briefly
     * after the widget is first shown.
     *
     * See setTerminalSizeHint() , isTerminalSizeHint()
     */
    void setTerminalSizeStartup(bool on) { _terminalSizeStartup=on; }

    void setBidiEnabled(bool set) { _bidiEnabled=set; }
    bool isBidiEnabled() { return _bidiEnabled; }

    /**
     * Sets the terminal screen section which is displayed in this widget.
     * When updateImage() is called, the display fetches the latest character image from the
     * the associated terminal screen window.
     *
     * In terms of the model-view paradigm, the ScreenWindow is the model which is rendered
     * by the TerminalDisplay.
     */
    void setScreenWindow( ScreenWindow* window );
    /** Returns the terminal screen section which is displayed in this widget.  See setScreenWindow() */
    ScreenWindow* screenWindow() const;

    static bool HAVE_TRANSPARENCY;

public slots:

    // Quick command panel
    void onQuickCommand(const QString &command, bool run);
    void runSshConnection(const QString &user, const QString &host, int port,
                          const QString &identity, const QString &password);
    // Output from the pty: used to answer the ssh password prompt when a
    // saved host supplied one.
    void onSessionOutput(const QString &text);
    void clearPendingSshPassword();

    /** 
     * Causes the terminal display to fetch the latest character image from the associated
     * terminal screen ( see setScreenWindow() ) and redraw the display.
     */
    void updateImage(); 
    /**
     * Causes the terminal display to fetch the latest line status flags from the 
     * associated terminal screen ( see setScreenWindow() ).  
     */ 
    void updateLineProperties();

    /** Copies the selected text to the clipboard. */
    void copyClipboard();
    /** 
     * Pastes the content of the clipboard into the 
     * display.
     */
    void pasteClipboard();
    /**
     * Pastes the content of the selection into the
     * display.
     */
    void pasteSelection();

	/** 
 	  * Changes whether the flow control warning box should be shown when the flow control
 	  * stop key (Ctrl+S) are pressed.
 	  */
	void setFlowControlWarningEnabled(bool enabled);
	
    /** 
	 * Causes the widget to display or hide a message informing the user that terminal
	 * output has been suspended (by using the flow control key combination Ctrl+S)
	 *
	 * @param suspended True if terminal output has been suspended and the warning message should
	 *				 	be shown or false to indicate that terminal output has been resumed and that
	 *				 	the warning message should disappear.
	 */ 
	void outputSuspended(bool suspended);

    /**
     * Sets whether the program whoose output is being displayed in the view
     * is interested in mouse events.
     *
     * If this is set to true, mouse signals will be emitted by the view when the user clicks, drags
     * or otherwise moves the mouse inside the view.
     * The user interaction needed to create selections will also change, and the user will be required
     * to hold down the shift key to create a selection or perform other mouse activities inside the 
     * view area - since the program running in the terminal is being allowed to handle normal mouse
     * events itself.
     *
     * @param usesMouse Set to true if the program running in the terminal is interested in mouse events
     * or false otherwise.
     */
    void setUsesMouse(bool usesMouse);
  
    /** See setUsesMouse() */
    bool usesMouse() const;

    /** 
     * Shows a notification that a bell event has occurred in the terminal.
     * TODO: More documentation here
     */
    void bell(const QString& message);

signals:

    /**
     * Emitted when the user presses a key whilst the terminal widget has focus.
     */
    void keyPressedSignal(QKeyEvent *e);

    /**
     * Emitted when the user presses the suspend or resume flow control key combinations 
     * 
     * @param suspend true if the user pressed Ctrl+S (the suspend output key combination) or
     * false if the user pressed Ctrl+Q (the resume output key combination)
     */
    void flowControlKeyPressed(bool suspend);
    
    /** 
     * A mouse event occurred.
     * @param button The mouse button (0 for left button, 1 for middle button, 2 for right button, 3 for release)
     * @param column The character column where the event occurred
     * @param line The character row where the event occurred
     * @param eventType The type of event.  0 for a mouse press / release or 1 for mouse motion
     */
    void mouseSignal(int button, int column, int line, int eventType);
    void changedFontMetricSignal(int height, int width);
    void changedContentSizeSignal(int height, int width);

    /** 
     * Emitted when the user right clicks on the display, or right-clicks with the Shift
     * key held down if usesMouse() is true.
     *
     * This can be used to display a context menu.
     */
    void configureRequest( TerminalDisplay*, int state, const QPoint& position );

   void isBusySelecting(bool);
   void sendStringToEmu(const char*);

protected:
    virtual bool event( QEvent * );

    // Finger gestures: long press = line selection + copy/paste menu,
    // two fingers = pinch to zoom or drag to scroll the scrollback.
    virtual void touchEvent( QTouchEvent * );

    virtual void paintEvent( QPaintEvent * );

    virtual void showEvent(QShowEvent*);
    virtual void hideEvent(QHideEvent*);
    virtual void resizeEvent(QResizeEvent*);

    virtual void fontChange(const QFont &font);

    virtual void keyPressEvent(QKeyEvent* event);
    virtual void keyReleaseEvent(QKeyEvent* event);
    virtual void focusOutEvent(QFocusEvent* event);
    virtual void mouseDoubleClickEvent(QMouseEvent* ev);
    virtual void mousePressEvent( QMouseEvent* );
    virtual void mouseReleaseEvent( QMouseEvent* );
    virtual void mouseMoveEvent( QMouseEvent* );
    virtual void extendSelection( const QPoint& pos );
    virtual void wheelEvent( QWheelEvent* );

    virtual bool focusNextPrevChild( bool next );
    
    // drag and drop
    virtual void dragEnterEvent(QDragEnterEvent* event);
    virtual void dropEvent(QDropEvent* event);
    void doDrag();
    enum DragState { diNone, diPending, diDragging };

    struct _dragInfo {
      DragState       state;
      QPoint          start;
      QDrag           *dragObject;
    } dragInfo;

    virtual int charClass(quint16) const;

    void clearImage();

    void mouseTripleClickEvent(QMouseEvent* ev);

    // reimplemented
    virtual void inputMethodEvent ( QInputMethodEvent* event );
    virtual QVariant inputMethodQuery( Qt::InputMethodQuery query ) const;

protected slots:

    void scrollBarPositionChanged(int value);
    void blinkEvent();
    void blinkCursorEvent();
    void refreshWatchdog();
    // Paints into the backing store directly, without going through the
    // update()/repaint() machinery. Used only when that machinery demonstrably
    // dropped the request.
    void forceRepaintNow();
    
    //Renables bell noises and visuals.  Used to disable further bells for a short period of time
    //after emitting the first in a sequence of bell events.
    void enableBell();

private slots:

    void swapColorTable();
    void onTouchLongPress();  // finger held down: select the line, show the menu
    void tripleClickTimeout();  // resets possibleTripleClick
    void onSymbolChosen(const QString &text);
    void onSymbolControlKey(const QString &bytes, bool keepOpen);
    void onImeCandidateChosen(int index);
    void onImePageRequested(int delta);
    void onKeyBarClicked(const QByteArray &bytes);
    void onDisconnectReconnect();   // "重连" on the dropped-connection banner
    void onDisconnectDismiss();     // "x" on the same banner
    void showSshDiagnostics();      // tail of data/ssh.log after a failed login

private:

    // Writes to the pty of this tab (falls back to the active-tab fd if no
    // session was attached).  All input paths funnel through here.
    void writeInputBytes(const char *b, int n);

    // -- Drawing helpers --

    // divides the part of the display specified by 'rect' into
    // fragments according to their colors and styles and calls
    // drawTextFragment() to draw the fragments 
    void drawContents(QPainter &paint, const QRect &rect);

    // Pure geometry, no state: the widget rect of one grid row, and the whole
    // character grid.  paintEvent() works in rows because a row is the only
    // unit that can be repainted without ever leaving a strip of the previous
    // frame behind.
    QRect rowRect(int row) const;
    QRect textAreaRect() const;
    // draws a section of text, all the text in this section
    // has a common color and style
    void drawTextFragment(QPainter& painter, const QRect& rect, 
                          const QString& text, const Character* style); 
    // draws the background for a text fragment
    // if useOpacitySetting is true then the color's alpha value will be set to
    // the display's transparency (set with setOpacity()), otherwise the background
    // will be drawn fully opaque
    void drawBackground(QPainter& painter, const QRect& rect, const QColor& color,
						bool useOpacitySetting);
    // draws the cursor character
    void drawCursor(QPainter& painter, const QRect& rect , const QColor& foregroundColor, 
                                       const QColor& backgroundColor , bool& invertColors);
    // draws the characters or line graphics in a text fragment
    void drawCharacters(QPainter& painter, const QRect& rect,  const QString& text, 
                                           const Character* style, bool invertCharacterColor);
    // draws one colour emoji out of the pre-rendered atlas instead of a glyph.
    // 'gridX'/'gridY' is the cell the emoji starts in, 'columns' is how many
    // cells it covers (two, like every other double width character) and
    // 'atlasIndex' is the cell in the atlas.
    void drawEmojiFragment(QPainter& painter, int gridX, int gridY, int columns,
                            int atlasIndex, const Character* style);
    // draws a string of line graphics
	void drawLineCharString(QPainter& painter, int x, int y, 
                            const QString& str, const Character* attributes);

    // draws the preedit string for input methods
    void drawInputMethodPreeditString(QPainter& painter , const QRect& rect);

    // --

    // maps an area in the character image to an area on the widget 
    QRect imageToWidget(const QRect& imageArea) const;

    // Left edge of character column 0 in widget coordinates, including the
    // centring offset that drawContents() applies.  Every other place that
    // maps between grid and widget - dirty rects, scroll rects, cursor,
    // selection, touch hit testing - must use this same origin.  Computing a
    // dirty rect without it leaves a vertical strip of the previous frame
    // along the right edge of every line: that is the "ghosting" the users
    // see in full screen apps.
    int textOriginX() const;

    // maps a point on the widget to the position ( ie. line and column ) 
    // of the character at that point.
    void getCharacterPosition(const QPoint& widgetPoint,int& line,int& column) const;

    // the area where the preedit string for input methods will be draw
    QRect preeditRect() const;

    // shows a notification window in the middle of the widget indicating the terminal's
    // current size in columns and lines
    void showResizeNotification();

    // scrolls the image by a number of lines.  
    // 'lines' may be positive ( to scroll the image down ) 
    // or negative ( to scroll the image up )
    // 'region' is the part of the image to scroll - currently only
    // the top, bottom and height of 'region' are taken into account,
    // the left and right are ignored.
    void scrollImage(int lines , const QRect& region);

    void calcGeometry();
    void propagateSize();
    void updateImageSize();
    void makeImage();
    
    void paintFilters(QPainter& painter);

	// returns a region covering all of the areas of the widget which contain
	// a hotspot
	QRegion hotSpotRegion() const;

	// returns the position of the cursor in columns and lines
	QPoint cursorPosition() const;

    // the window onto the terminal screen which this display
    // is currently showing.  
    QPointer<ScreenWindow> _screenWindow;

    bool _allowBell;

    QGridLayout* _gridLayout;

    bool _fixedFont; // has fixed pitch
    int  _fontHeight;     // height
    int  _fontWidth;     // width
    int  _fontAscent;     // ascend

    int _leftMargin;    // offset
    int _topMargin;    // offset

    int _lines;      // the number of lines that can be displayed in the widget
    int _columns;    // the number of columns that can be displayed in the widget
    
    int _usedLines;  // the number of lines that are actually being used, this will be less
                    // than 'lines' if the character image provided with setImage() is smaller
                    // than the maximum image size which can be displayed

    int _usedColumns; // the number of columns that are actually being used, this will be less
                     // than 'columns' if the character image provided with setImage() is smaller
                     // than the maximum image size which can be displayed
    
    int _contentHeight;
    int _contentWidth;
    Character* _image; // [lines][columns]
    Character* _snapshot;   // grid as of the last successful paint (row memcmp base)
    bool _snapshotValid;    // false forces the next paint to redraw every row
               // only the area [usedLines][usedColumns] in the image contains valid data

    int _imageSize;
    QVector<LineProperty> _lineProperties;

    ColorEntry _colorTable[TABLE_COLORS];
    uint _randomSeed;

    bool _resizing;
    bool _terminalSizeHint;
    bool _terminalSizeStartup;
    bool _bidiEnabled;
    bool _mouseMarks;

    QPoint  _iPntSel; // initial selection point
    QPoint  _pntSel; // current selection point
    QPoint  _tripleSelBegin; // help avoid flicker
    int     _actSel; // selection state
    bool    _wordSelectionMode;
    bool    _lineSelectionMode;
    bool    _preserveLineBreaks;
    bool    _columnSelectionMode;

    QClipboard*  _clipboard;
    QScrollBar* _scrollBar;
    ScrollBarPosition _scrollbarLocation;
    QString     _wordCharacters;
    int         _bellMode;

    bool _blinking;   // hide text in paintEvent
    bool _hasBlinker; // has characters to blink
    QList<int> _blinkLines;  // rows that contain RE_BLINK text (blinkEvent repaints only these)
    bool _needsFullRepaint;  // output arrived while the tab was hidden
    int  _imgUpdates;        // updateImage() calls, for the render diagnostic
    int  _paintedUpdate;     // value of _imgUpdates at the last paintEvent
    int  _watchdogTries;     // consecutive watchdog attempts that changed nothing
    bool _inPaint;           // inside paintEvent()/forceRepaintNow()
    int  _forceCount;        // direct QPainter paints of the backing store
    qint64 _lastIdleProbeMs; // last paint-channel liveness probe (full repaint)
    qint64 _lastTickMs;      // watchdog clock, detects a stalled UI thread
    bool _cursorBlinking;     // hide cursor in paintEvent
    bool _hasBlinkingCursor;  // has blinking cursor enabled
    bool _ctrlDrag;           // require Ctrl key for drag
    TripleClickMode _tripleClickMode;
    bool _isFixedSize; //Columns / lines are locked.
    QTimer* _blinkTimer;  // active when hasBlinker
    QTimer* _refreshTimer; // watchdog: output on the grid but not on screen
    QTimer* _blinkCursorTimer;  // active when hasBlinkingCursor

    // Term50-style key layer state
    bool    _metaArmed;        // sticky CTRL layer (no entry point any more: right Shift is hold-only)
    bool    _ctrlHeld;         // right Shift held => acts as Ctrl
    int     _lastShiftNative;  // native virtual key of the last Shift (diag)
    int     _lastShiftScan;    // native scan code of the last Shift (diag)
    bool    _lastShiftWasRight;// was the last Shift the right-hand one
    QLabel* _metaBadge;        // "CTRL" indicator, created lazily
    CSymbolPanel* _symPanel;   // Term50 symmenu grid, created lazily
    bool          _imeOn;      // pinyin input active (Alt+Enter toggles)
    qint64        _imeCommitMs; // when the last commit landed (repeat guard)
    cjk_ime_t*    _ime;        // pinyin engine, created lazily
    CImePanel*    _imePanel;   // candidate strip, created lazily
    int           _bottomReserve; // pixels kept free under the last row
    bool          _suppressSizeHint; // no "Size: 80 x 22" box for our own resizes
    QString       _imeRaw;     // letters as typed (case kept), flushed by Enter
    QLabel*       _imeBadge;   // "中" indicator while the IME is on
    CKeyBar*      _keyBar;     // custom key strip, created lazily
    bool          _keyBarOn;   // strip visible (QSettings KeyBarOn)
    void refreshBottomReserve();   // strip heights -> pty rows
    CCommandPanel* _cmdPanel;  // quick commands / ssh hosts, created lazily
    QString       _sshPendingPwd; // password waiting for the ssh prompt
    QString       _sshTail;       // last output chars, catches split prompts
    QTimer*       _sshPwdTimer;   // gives up waiting after a while
    int           _sshPwdTries;   // how many times we already typed it
    void sendPastedText(const QString &text);   // the actual paste, after the guard

    // -- dropped connection ----------------------------------------------
    QString       _lastSshCmd;      // the command that started the session
    QString       _lastSshUser;
    QString       _lastSshHost;
    QString       _lastSshIdentity;
    QString       _lastSshPassword;
    int           _lastSshPort;
    QString       _dcTail;          // recent output, scanned for ssh farewells
    QString       _sshTailForDiag;  // same, but watched for "permission denied"
    bool          _dcShown;         // banner already up, do not re-detect
    bool          _sshDiagShown;    // already dumped the ssh -v tail once
    QWidget*      _dcBanner;        // "连接已断开 / 重连", created lazily
    QLabel*       _dcLabel;
    void buildDisconnectBanner();
    void layoutDisconnectBanner();
    void showDisconnectBanner();
    void hideDisconnectBanner();

    // -- touch gesture state --
    QTimer*       _tsLongTimer;   // fires when a finger stays put
    int           _tsMode;        // 0 none, 1 one finger, 2 two fingers
    bool          _tsMoved;       // the single finger travelled too far for a tap
    bool          _tsLongFired;   // the hold was recognised, a drag now extends the selection
    int           _tsLongStage;   // 0 idle, 1 line lit, 2 menu opened by the timer
    bool          _tsMenuShown;   // the hold timer already opened the menu
    QPoint        _tsStart;       // where the finger came down
    qreal         _tsPinchBase;   // finger distance when the pinch started
    int           _tsPinchPx;     // font pixel size at that moment
    int           _tsPinchCur;    // last applied size, avoids redundant re-layouts
    int           _tsTwoMode;     // 0 undecided, 1 scrolling, 2 zooming
    qreal         _tsBaseY;       // average finger Y when the gesture started
    qreal         _tsLastY;       // average finger Y at the previous move
    qreal         _tsScrollAcc;   // sub-line scrolling remainder
    bool          _tsTouching;    // a finger is on the screen right now
    bool          _tsScrolling;   // the single finger is dragging the scrollback
    qreal         _tsDragLastY;   // finger Y at the previous move, drag-to-scroll
    qint64        _tsLastTapMs;   // when the previous tap lifted, for double tap
    QPoint        _tsLastTapPos;  // where that tap was, so a far one is not a pair
    void selectLineAt( const QPoint& pos, int* absLine );
    void selectWordAt( const QPoint& pos );
    void extendTouchSelection( const QPoint& pos );
    void showTouchMenu( const QPoint& pos );
    void copySelectionToClipboard();
    void sendCtrlKey(QKeyEvent* event);   // Ctrl+<key> for the meta layer
    void handleMetaKey(QKeyEvent* event);
    // Alternate screen (vi/less/top/claude/pi ...) has no local history, so
    // a drag or wheel there is forwarded to the application.
    bool scrollAlternateScreen(int lines);

//    KMenu* _drop;
    QString _dropText;
    int _dndFileCount;

    bool _possibleTripleClick;  // is set in mouseDoubleClickEvent and deleted
                               // after QApplication::doubleClickInterval() delay


    QLabel* _resizeWidget;
    QTimer* _resizeTimer;

	bool _flowControlWarningEnabled;

    //widgets related to the warning message that appears when the user presses Ctrl+S to suspend
    //terminal output - informing them what has happened and how to resume output
    QLabel* _outputSuspendedLabel; 
    	
    uint _lineSpacing;

    bool _colorsInverted; // true during visual bell

    QSize _size;
	
    QRgb _blendColor;

    // list of filters currently applied to the display.  used for links and
    // search highlight
    TerminalImageFilterChain* _filterChain;
    QRect _mouseOverHotspotArea;

    KeyboardCursorShape _cursorShape;

    // custom cursor color.  if this is invalid then the foreground
    // color of the character under the cursor is used
    QColor _cursorColor;  


    struct InputMethodData
    {
        QString preeditString;
        QRect previousPreeditRect;
    };
    InputMethodData _inputMethodData;

    // pty of the tab this display belongs to (see setInputSession)
    CShellSession *_inputSession;

    static bool _antialiasText;   // do we antialias or not

    //the delay in milliseconds between redrawing blinking text
    static const int BLINK_DELAY = 500;
	static const int DEFAULT_LEFT_MARGIN = 1;
	static const int DEFAULT_TOP_MARGIN = 1;
	// The grid is height/fontHeight rows, so whatever is left over piles up
	// under the last row.  On 720x720 that remainder is one pixel, which puts
	// the cursor block straight against the key strip - and it changes when
	// the strip comes and goes, so the gap looked random.  A constant pad makes
	// the worst case a design value instead of an accident of the screen size.
	static const int DEFAULT_BOTTOM_PAD = 6;

public:
    static void setTransparencyEnabled(bool enable)
    {
        HAVE_TRANSPARENCY = enable;
    }
};

}

#endif // TERMINALDISPLAY_H
