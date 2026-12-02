/*
 * Copyright (C) 2013 BGmot <support@tm-k.com>
 */
#ifndef MYSYSTEMMENU_H
#define MYSYSTEMMENU_H
#include <QtGui/QWidget>
#include <QtGui/QToolButton>
#include "mysettingswindow.h"
#include "settingsitems.h"
#include "uitheme.h"

class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;
class QWidget;

// The card that opens from the gear at the right end of the tab strip (and
// from a swipe down at the top bezel).
//
// It is a card, not a full screen sheet: the tab strip stays visible and
// usable, so an option can be changed and the terminal can be looked at
// without going through a separate window.  The full settings page still
// exists for the things that need room (the key strip editor).
//
// The quick options in the card and the options on the full page come from
// the same list (settingsitems.h), so a value shown here is the value shown
// there and a change made here is the change made there.
class CMySystemMenu : public QWidget
{
	Q_OBJECT

public:
    CMySystemMenu(QWidget *parent);
    int MenuInit();
    void SetGeometry();
    virtual ~CMySystemMenu(){};

    // The two entries at the bottom of the card: a push button with an
    // icon, a title and a subtitle laid out inside it.
    QPushButton *btnSettings;
    QPushButton *btnCmds;
    CMySettingsWindow *wdgSettingsWindow;

    // True when a global point lands inside the scrolling part of the card.
    // The main window uses this to tell a scroll drag apart from the swipe
    // up that dismisses the card.
    bool inScrollArea(const QPoint &globalPos) const;

protected:
    // The menu is a floating card, not a grey strip: draw it by hand.
    void paintEvent(QPaintEvent *event);
    // The card may have been hidden for a while: read the values back
    // before it appears.
    void showEvent(QShowEvent *event);

private slots:
	void on_btnSettings_clicked();
	void on_btnCmds_clicked();
	// A quick option changed in the card: apply it and refresh the text.
	void onQuickChoice(int index);
	void onQuickToggle(bool on);

private:
	void buildQuickRows();
	void refreshQuickRows();
	void updateSummary();

	QWidget       *_quickBox;   // the quick settings block
	QVBoxLayout   *_quickLayout;
	UiTheme::ScrollPane *_scroll;  // the block scrolls when it does not fit
	SettingsRows   _quickRows;
	QComboBox     *_fontSize;
	QComboBox     *_history;
	QComboBox     *_scrollBar;
	QToolButton   *_osc52;
	QToolButton   *_proxy;
	QLabel        *_summary;    // one line: what the card currently is
};

#endif
