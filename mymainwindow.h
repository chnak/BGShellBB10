/*
 * Copyright (C) 2013 BGmot <support@tm-k.com>
 */
#ifndef MYMAINWINDOW_H
#define MYMAINWINDOW_H
#include <QtGui/QMainWindow>

class QTermWidget;

class CMyMainWindow : public QMainWindow
{
	Q_OBJECT

	public:
		int nFontSize;

    CMyMainWindow();
    virtual bool event(QEvent *e);
    void ReadAndApplyProxySettings();
public slots:
    // Tab strip notifications (see csessiontabs.h).  The active tab decides
    // which pty the keyboard, the SYM panel and the trackpad talk to.
    void sessionCurrentChanged(int index);
    void sessionNew();
    void sessionClose(int index);
    void sessionFinished();
    // OSC 0 / OSC 2 pushed a new title for the tab that owns the sender.
    void sessionTitleChanged(const QString &title);
    // Show / dismiss the menu under the gear at the right of the strip.
    void sessionMenu();
    // The two entries of that menu.  Each opens a page in the same strip, so
    // the settings and the common commands sit next to the shells.
    void openSettingsTab();
    void openCommonTab();
    // A command from the common list goes into the shell that is in front.
    void runCommonCommand(const QString &command, bool run);
    void runCommonSsh(const QString &user, const QString &host, int port,
                      const QString &identity, const QString &password);

protected:
    // QEvent::PlatformPanel only arrives for the swipe-DOWN edge gesture, so
    // the menu cannot be dismissed by swiping back up unless we watch for it.
    virtual bool eventFilter(QObject *watched, QEvent *event);

private slots:
    // Close the tool page the sender belongs to.  It is a slot because the
    // page announces it with closeRequested().
    void closeToolPage();

private:
    // Find an already open tool page, or -1.
    int findToolPage(const QString &objectName) const;
    // The shell the user was last in.  When a tool page is in front this
    // is still where a command from the common list has to go.
    QTermWidget *currentShell() const;

    int  _menuDownY;     // screen Y where the current touch started
    bool _menuTracking;  // that touch began while the menu was open
    bool _menuSwallow;   // ...it landed on the terminal: eat the whole gesture
};

#endif
