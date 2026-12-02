/*
 * Copyright (C) 2013 BGmot <support@tm-k.com>
 */
#ifndef MYSYSTEMMENU_H
#define MYSYSTEMMENU_H
#include <QtGui/QWidget>
#include <QtGui/QToolButton>

class QComboBox;
class QLabel;
class QVBoxLayout;
class QWidget;

// The little menu that drops down from the gear at the right end of the tab
// strip.
//
// It holds two entries and nothing else:
//
//   设置   the settings, opened as a tab of the strip
//   常用   the common commands, opened as a tab of the strip
//
// Both open as a page in the same strip the shells live in, so the user can
// flip between a terminal and the settings without leaving the app.
class CMySystemMenu : public QWidget
{
	Q_OBJECT

public:
    CMySystemMenu(QWidget *parent);
    int MenuInit();
    void SetGeometry();

    QToolButton *btnSettings;
    QToolButton *btnCommon;

signals:
    /** The user picked 设置 - open the settings as a tab. */
    void settingsRequested();
    /** The user picked 常用 - open the common commands as a tab. */
    void commonRequested();

protected:
    // The menu is a floating card, not a grey strip: draw it by hand.
    void paintEvent(QPaintEvent *event);
};

#endif
