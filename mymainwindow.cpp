/*
 * Copyright (C) 2013 BGmot <support@tm-k.com>
 */
#include <QtCore/QDebug>
#include <QtCore/QEvent>
#include <QtCore/QSettings>
#include <QtCore/QFile>
#include <QtGui/QMessageBox>
#include <QtGui/QPalette>
#include <QtGui/QTouchEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QColor>
#include <QtCore/QDir>
#include <bps/netstatus.h>
#include <qplatformnativeinterface_qpa.h>
#include <qapplication.h>

#include "mymainwindow.h"
#include "mysystemmenu.h"
#include "bgshelldirs.h"
#include "settingspage.h"
#include "cmdpanel.h"
#include "qtermwidget.h"
#include "csessiontabs.h"
#include "cshell.h"

extern CMySystemMenu *SystemMenu;
extern CMyMainWindow *mainWindow;
extern QTermWidget *console;
extern CSessionTabs *sessionTabs;
extern int gActiveFd;
extern QFont font;
QTermWidget *bgshellCreateSession();
void bgshellCloseSession(int index);
// A tab whose shell ended by itself needs a different prompt from one the user
// closed on purpose.
void bgshellSessionEnded(int index);
#define SSH_CONFIG_FNAME (bgshellDataPath(QString::fromLatin1("data/.ssh/config")))
#define SSH_CONFIG_FNAME_TMP (bgshellDataPath(QString::fromLatin1("data/.ssh/config.tmp")))
#define SSH_PROXY_AUTH_FNAME (bgshellDataPath(QString::fromLatin1("data/.ssh/myauth")))

CMyMainWindow::CMyMainWindow() :
	QMainWindow(),
	_menuDownY(0),
	_menuTracking(false),
	_menuSwallow(false)
{
	// Behind the terminal (e.g. while the keyboard resizes it) never show
	// the default grey: paint the same backdrop the terminal uses.
	QPalette pal = palette();
	pal.setColor(QPalette::Window, QColor(0x0b, 0x0e, 0x11));
	setPalette(pal);
	setAutoFillBackground(true);

	QSettings settings;
	int nConfigFontSize = settings.value("FontSize").toInt();
	if (nConfigFontSize != 0)
		nFontSize = nConfigFontSize;
	else
		nFontSize = 22;
	// Watch touches ourselves: the framework only reports the swipe-DOWN
	// edge gesture (PlatformPanel), never the swipe back up.
	qApp->installEventFilter(this);
	ReadAndApplyProxySettings();
}

bool CMyMainWindow::event(QEvent *e){
    //qDebug()<<"CMyMainWindow::event() type="<<e->type();
	if (e->type() ==  QEvent::PlatformPanel){
		// Swipe-down: the menu under the gear opens and closes.
		if (SystemMenu->isVisible()){
			SystemMenu->hide();
		}else{
			SystemMenu->raise();
			SystemMenu->show();
		}
	}
	return QMainWindow::event(e);
}

// True when the object is one of ours: the menu, something inside it, or a
// tool page.  A tap on one of these is not a tap "outside".
static bool belongsToUs(QObject *obj, QWidget *menu, CSessionTabs *tabs)
{
	for (QObject *o = obj; o != NULL; o = o->parent()) {
		if (o == menu)
			return true;
		// A page of the strip that is not a shell session: the settings
		// page and the common commands page.
		QWidget *w = qobject_cast<QWidget *>(o);
		if (w && tabs && tabs->indexOfPage(w) >= 0 &&
		    tabs->isToolPage(tabs->indexOfPage(w)))
			return true;
	}
	return false;
}

// The tab strip at the top of the screen.  It stays usable while the menu
// is open, so a tap there must reach it and not be swallowed.
static QRect tabStripRect()
{
	if (!sessionTabs)
		return QRect();
	return QRect(sessionTabs->mapToGlobal(QPoint(0, 0)),
	             QSize(sessionTabs->width(), sessionTabs->barHeight()));
}

// The framework only reports "the user swiped down" (QEvent::PlatformPanel).
// A menu that opens but cannot be swiped away feels broken, so while it is up:
//   swipe up   -> close it
//   tap below  -> close it and swallow the tap, so nothing gets typed
bool CMyMainWindow::eventFilter(QObject *watched, QEvent *event)
{
	// Cheap guard: the filter is installed application-wide, so ignore every
	// event that cannot move or dismiss the menu.
	switch (event->type()){
	case QEvent::TouchBegin:
	case QEvent::TouchUpdate:
	case QEvent::TouchEnd:
	case QEvent::MouseButtonPress:
	case QEvent::MouseMove:
	case QEvent::MouseButtonRelease:
		break;
	default:
		return QMainWindow::eventFilter(watched, event);
	}

	// Finish eating a gesture that already dismissed the menu; otherwise the
	// terminal would be left holding a half-finished press.
	if (_menuSwallow){
		switch (event->type()){
		case QEvent::TouchEnd:
		case QEvent::MouseButtonRelease:
			_menuSwallow = false;
			break;
		default:
			break;
		}
		return true;
	}

	if (SystemMenu && SystemMenu->isVisible()){
		// The menu is a small drop-down, so "outside" means outside the menu
		// rectangle - otherwise a tap to its left would fall through to the
		// terminal and be typed.
		const QRect menuRect(SystemMenu->mapToGlobal(QPoint(0, 0)),
		                     SystemMenu->size());
		const QRect stripRect = tabStripRect();

		switch (event->type()){
		case QEvent::TouchBegin: {
			QTouchEvent *pTouch = static_cast<QTouchEvent *>(event);
			if (!pTouch->touchPoints().isEmpty()){
				const QPointF sp = pTouch->touchPoints().at(0).screenPos();
				const QPoint pt((int)sp.x(), (int)sp.y());
				_menuDownY = (int)sp.y();
				_menuTracking = true;
				if (stripRect.contains(pt)){
					// On the tab strip: let it through.
					_menuTracking = false;
					break;
				}
				if (!menuRect.contains(pt) &&
				    !belongsToUs(watched, SystemMenu, sessionTabs)){
					// Finger landed outside the menu.
					SystemMenu->hide();
					if (console)
						console->setFocus();
					_menuTracking = false;
					_menuSwallow = true;
					return true;
				}
			}
			break;
		}
		case QEvent::TouchUpdate: {
			QTouchEvent *pTouch = static_cast<QTouchEvent *>(event);
			if (_menuTracking && !pTouch->touchPoints().isEmpty()){
				const int nY = (int)pTouch->touchPoints().at(0).screenPos().y();
				if (_menuDownY - nY > 60){        // finger travelled upwards
					SystemMenu->hide();
					if (console)
						console->setFocus();
					_menuTracking = false;
				}
			}
			break;
		}
		case QEvent::TouchEnd:
				_menuTracking = false;
			break;
		case QEvent::MouseButtonPress: {
			// Same for a mouse (host build / simulator) -- and a fallback for
			// platforms that turn touches into mouse events.
			QMouseEvent *pMouse = static_cast<QMouseEvent *>(event);
			if (stripRect.contains(pMouse->globalPos())){
				// On the tab strip: let it through.
				_menuTracking = false;
				break;
			}
			if (!menuRect.contains(pMouse->globalPos()) &&
			    !belongsToUs(watched, SystemMenu, sessionTabs)){
				SystemMenu->hide();
				if (console)
					console->setFocus();
				_menuSwallow = true;
				return true;
			}
			_menuDownY = (int)pMouse->globalY();
			_menuTracking = true;
			break;
		}
		case QEvent::MouseMove: {
			QMouseEvent *pMouse = static_cast<QMouseEvent *>(event);
			if (_menuTracking && (_menuDownY - (int)pMouse->globalY()) > 60){
				SystemMenu->hide();
				if (console)
					console->setFocus();
				_menuTracking = false;
			}
			break;
		}
		case QEvent::MouseButtonRelease:
			_menuTracking = false;
			break;
		default:
			break;
		}
	}

	return QMainWindow::eventFilter(watched, event);
}

// ---------------------------------------------------------------------------
// The tool pages: the settings and the common commands.
//
// They live in the same strip as the shells, so the user can flip between a
// terminal and the settings without losing either.
// ---------------------------------------------------------------------------

// Find an open tool page by the object name its widget carries.
int CMyMainWindow::findToolPage(const QString &objectName) const
{
	if (!sessionTabs)
		return -1;
	for (int i = 0; i < sessionTabs->count(); ++i) {
		QWidget *page = sessionTabs->pageAt(i);
		if (page && page->objectName() == objectName)
			return i;
	}
	return -1;
}

void CMyMainWindow::openSettingsTab()
{
	if (SystemMenu)
		SystemMenu->hide();
	if (!sessionTabs)
		return;

	// Already open?  Just switch to it.
	int idx = findToolPage(QString::fromLatin1("settingsPage"));
	if (idx >= 0) {
		sessionTabs->setCurrentIndex(idx);
		return;
	}

	CSettingsPage *page = new CSettingsPage(sessionTabs);
	page->Init();
	connect(page, SIGNAL(closeRequested()), this, SLOT(closeToolPage()));
	sessionTabs->addPage(page, QString::fromUtf8("设置"));
}

void CMyMainWindow::openCommonTab()
{
	if (SystemMenu)
		SystemMenu->hide();
	if (!sessionTabs)
		return;

	int idx = findToolPage(QString::fromLatin1("commonPage"));
	if (idx >= 0) {
		sessionTabs->setCurrentIndex(idx);
		return;
	}

	CCommandPanel *page = new CCommandPanel(sessionTabs);
	page->setObjectName(QString::fromLatin1("commonPage"));
	connect(page, SIGNAL(commandChosen(QString,bool)),
	        this, SLOT(runCommonCommand(QString,bool)));
	connect(page, SIGNAL(sshChosen(QString,QString,int,QString,QString)),
	        this, SLOT(runCommonSsh(QString,QString,int,QString,QString)));
	connect(page, SIGNAL(closeRequested()), this, SLOT(closeToolPage()));
	sessionTabs->addPage(page, QString::fromUtf8("常用"));
	page->popup();     // load the lists now that the page has room
}

// A command from the common list runs in a tab of its own.
//
// It used to be typed into whatever shell was in front.  That looked like
// nothing happened: the user was still looking at the 常用 page and the
// output was one tab away.  A tab of its own both shows the result at once
// and leaves the shell the user was working in alone.
void CMyMainWindow::runCommonCommand(const QString &command, bool run)
{
	QTermWidget *term = bgshellCreateSession();   // adds the tab and switches to it
	if (!term)
		return;
	term->runQuickCommand(command, run);
}

void CMyMainWindow::runCommonSsh(const QString &user, const QString &host,
                                 int port, const QString &identity,
                                 const QString &password)
{
	QTermWidget *term = bgshellCreateSession();
	if (!term)
		return;
	term->runSshConnection(user, host, port, identity, password);
}

// The page asked to close itself.
void CMyMainWindow::closeToolPage()
{
	// The signal carries no argument, so the page is the sender.
	QWidget *page = qobject_cast<QWidget *>(QObject::sender());
	if (!page || !sessionTabs)
		return;
	const int idx = sessionTabs->indexOfPage(page);
	if (idx < 0)
		return;
	sessionTabs->removePage(idx);
}

// ---------------------------------------------------------------------------
// Multi-session plumbing
//
// "console" is kept as the one global pointer every other file already uses;
// switching tabs simply repoints it (and the pty the key handlers write to).
// ---------------------------------------------------------------------------
void CMyMainWindow::sessionCurrentChanged(int index)
{
    Q_UNUSED(index);
    if (!sessionTabs)
        return;

    // Switching tabs means the user has moved on; the menu under the gear
    // would only be in the way.
    if (SystemMenu && SystemMenu->isVisible())
        SystemMenu->hide();

    QTermWidget *term = qobject_cast<QTermWidget *>(sessionTabs->currentPage());
    if (!term) {
        // A tool page (the settings, the common commands) is in front.  It
        // has no pty, so "console" keeps pointing at the shell the user
        // was last in - that is the shell a command from the common list
        // has to go to.
        QTermWidget *shell = currentShell();
        if (!shell) {
            // No shell left at all: do not leave a pointer to a deleted
            // widget behind, the next key handler would dereference it.
            console   = NULL;
            gActiveFd = -1;
            return;
        }
        // If the shell we pointed at was the one just closed, take this one.
        if (console != shell) {
            bool alive = false;
            for (int i = 0; i < sessionTabs->count(); ++i) {
                if (sessionTabs->pageAt(i) == console) {
                    alive = true;
                    break;
                }
            }
            if (!alive) {
                console   = shell;
                gActiveFd = shell->shell() ? shell->shell()->fd() : -1;
            }
        }
        // Do not focus the shell here: it is not on screen, and giving
        // it focus would raise the keyboard over the page the user opened.
        return;
    }

    console   = term;
    gActiveFd = term->shell() ? term->shell()->fd() : -1;

    // The font setting may have changed while another tab was visible.
    term->setTerminalFont(::font);
    term->setFocus();
}

// The shell the user was last in.  When a tool page is in front this is
// still where a command has to go.
QTermWidget *CMyMainWindow::currentShell() const
{
    if (!sessionTabs)
        return NULL;

    // Prefer the shell the user was last in.  "console" is repointed on
    // every tab switch and cleared when its tab goes away, so a pointer
    // that is still one of the pages is a live one.
    if (console) {
        for (int i = 0; i < sessionTabs->count(); ++i) {
            if (sessionTabs->pageAt(i) == console)
                return console;
        }
    }

    for (int i = 0; i < sessionTabs->count(); ++i) {
        if (sessionTabs->isToolPage(i))
            continue;
        QTermWidget *term = qobject_cast<QTermWidget *>(sessionTabs->pageAt(i));
        if (term)
            return term;
    }
    return NULL;
}

void CMyMainWindow::sessionNew()
{
    bgshellCreateSession();
}

void CMyMainWindow::sessionClose(int index)
{
    // A tool page (the settings, the common commands) closes like any
    // other tab: it is just a page that happens to have no pty.
    if (sessionTabs && sessionTabs->isToolPage(index)) {
        sessionTabs->removePage(index);
        return;
    }
    bgshellCloseSession(index);
}

void CMyMainWindow::sessionFinished()
{
    QTermWidget *term = qobject_cast<QTermWidget *>(sender());
    if (!term || !sessionTabs)
        return;

    for (int i = 0; i < sessionTabs->count(); ++i) {
        if (sessionTabs->pageAt(i) == term) {
            bgshellSessionEnded(i);
            return;
        }
    }
}

void CMyMainWindow::sessionTitleChanged(const QString &title)
{
    QTermWidget *term = qobject_cast<QTermWidget *>(sender());
    if (!term || !sessionTabs || title.isEmpty())
        return;

    for (int i = 0; i < sessionTabs->count(); ++i) {
        if (sessionTabs->pageAt(i) == term) {
            sessionTabs->setPageTitle(i, title);
            return;
        }
    }
}

void CMyMainWindow::sessionMenu()
{
    if (!SystemMenu)
        return;
    if (SystemMenu->isVisible()) {
        SystemMenu->hide();
    } else {
        SystemMenu->raise();     // the tab strip is its sibling: stay on top
        SystemMenu->show();
    }
}

void CMyMainWindow::ReadAndApplyProxySettings(){
	// Read current proxy settings
    netstatus_proxy_details_t details;
    memset(&details, 0, sizeof(details));
    if (netstatus_get_proxy_details(&details) == BPS_FAILURE) {
    	qDebug() << QString("CMyMainWindow::ReadAndApplyProxySettings(): netstatus_get_proxy_details() failed");
        return;
    }
    QString host = details.http_proxy_host;
    int port = details.http_proxy_port;
    QString user = details.http_proxy_login_user;
    QString password = details.http_proxy_login_password;
    netstatus_free_proxy_details(&details);

    QDir SshDir(QString("data"));
    QDir SshDir1(bgshellDataPath(QString::fromLatin1("data/.ssh")));
    if (!SshDir1.exists())
    	if (!SshDir.mkdir(".ssh"))
    		qDebug() << "CMyMainWindow::ReadAndApplyProxySettings(): Can't create data/.ssh";

	QSettings settings;
	int nProxyOn = settings.value("HttpProxyOn").toInt();
	if (nProxyOn && !host.isEmpty()){
		// Proxy should be turned on

	    QString proxycommand;
		if (user.isEmpty()){
			proxycommand = "\tProxyCommand corkscrew " + host + " " + QString::number(port) + " %h %p\n";
			QFile fileSshProxyAuth(SSH_PROXY_AUTH_FNAME);
			if (fileSshProxyAuth.exists())
				fileSshProxyAuth.remove();
		}else{
		    // Create auth file
			QFile fileSshProxyAuth(SSH_PROXY_AUTH_FNAME);
		    if (fileSshProxyAuth.open(QIODevice::WriteOnly)){
		    	QString line = user + ":" + password + "\n";
		    	fileSshProxyAuth.write(line.toAscii());
		    	fileSshProxyAuth.close();
		    	fileSshProxyAuth.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
		    	proxycommand = "\tProxyCommand corkscrew " + host + " " + QString::number(port) + " %h %p ~/.ssh/myauth\n";
		    }else{
		    	qDebug() << "CMyMainWindow::ReadAndApplyProxySettings(): can't open " + SSH_PROXY_AUTH_FNAME + QString(" for writing");
		    	proxycommand = "\tProxyCommand corkscrew " + host + " " + QString::number(port) + " %h %p\n";
		    }
		}
		QFile fileSshConfig(SSH_CONFIG_FNAME);
		if (fileSshConfig.exists()){
			// file does exist
			if (!fileSshConfig.open(QIODevice::ReadOnly)){
				qDebug() << "CMyMainWindow::ReadAndApplyProxySettings(): can't open " + SSH_CONFIG_FNAME + QString(" for reading");
				return;
			}
			QFile fileSshConfigTmp(SSH_CONFIG_FNAME_TMP);
			if (!fileSshConfigTmp.open(QIODevice::WriteOnly)){
				qDebug() << "CMyMainWindow::ReadAndApplyProxySettings(): can't open " + SSH_CONFIG_FNAME_TMP + QString(" for writing");
				fileSshConfig.close();
				return;
			}
			bool bHostAllFound = false;
			bool bProxyCommandFound = false;
			QTextStream in(&fileSshConfig);
		    while (!in.atEnd()){
		    	QString line = in.readLine();
		    	if (bHostAllFound){
		    		if (!bProxyCommandFound){
		    			if (line.contains(QString("ProxyCommand"), Qt::CaseInsensitive)){
		    				bProxyCommandFound = true;
		    				fileSshConfigTmp.write(proxycommand.toAscii());
		    		}else{
		    				if (line.contains(QString("Host"), Qt::CaseInsensitive)){
		    					// Next "Host" block we need to write our proxy before
		    				QString dummy("ProxyCommand");
		    				bProxyCommandFound = true;
		    				fileSshConfigTmp.write(proxycommand.toAscii());
		    				}
		    				line += '\n';
		    				fileSshConfigTmp.write(line.toAscii());
		    			}
	    		}else{
	    			line += '\n';
	    			fileSshConfigTmp.write(line.toAscii());
	    		}
	    	}else{
		    	// "Host *" is not found yet
				if (line.contains(QString("Host *"), Qt::CaseInsensitive))
					bHostAllFound = true;
				line += '\n';
				fileSshConfigTmp.write(line.toAscii());
	    	}
		    }
	    	if (!bHostAllFound){
				fileSshConfigTmp.write("Host *\n");
				fileSshConfigTmp.write(proxycommand.toAscii());
	    	}else{
	    		if (!bProxyCommandFound)
	    			fileSshConfigTmp.write(proxycommand.toAscii());
	    	}
		    fileSshConfig.close();
		    fileSshConfig.remove();
		    fileSshConfigTmp.close();
		    fileSshConfigTmp.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
		    fileSshConfigTmp.rename(SSH_CONFIG_FNAME);

		    return;
		}else{
			// file does not exist, let's create it
			if (!fileSshConfig.open(QIODevice::WriteOnly)){
				qDebug() << "CMyMainWindow::ReadAndApplyProxySettings(): can't open " + SSH_CONFIG_FNAME + QString(" for writing");
				return;
			}
			fileSshConfig.write("Host *\n");
			fileSshConfig.write(proxycommand.toAscii());
			fileSshConfig.close();
			fileSshConfig.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
		}
	}else{
		// Proxy should be turned off
		QFile fileSshProxyAuth(SSH_PROXY_AUTH_FNAME);
		if (fileSshProxyAuth.exists())
			fileSshProxyAuth.remove();

		QFile fileSshConfig(SSH_CONFIG_FNAME);
		if (fileSshConfig.exists()){
			// file does exist, let's make sure that there is no proxy for Host *
			if (!fileSshConfig.open(QIODevice::ReadOnly)){
				qDebug() << "CMyMainWindow::ReadAndApplyProxySettings(): can't open " + SSH_CONFIG_FNAME + QString(" for reading");
				return;
			}
			QFile fileSshConfigTmp(SSH_CONFIG_FNAME_TMP);
			if (!fileSshConfigTmp.open(QIODevice::WriteOnly)){
				qDebug() << "CMyMainWindow::ReadAndApplyProxySettings(): can't open " + SSH_CONFIG_FNAME_TMP + QString(" for writing");
				fileSshConfig.close();
				return;
			}
			QTextStream in(&fileSshConfig);
		    while (!in.atEnd()){
		    	QString line = in.readLine();
		    	if (!line.contains(QString("ProxyCommand"), Qt::CaseInsensitive)){
		    		// Write everything except ProxyCommand into new file
		    		line += '\n';
		    		fileSshConfigTmp.write(line.toAscii());
		    	}
		    }
		    fileSshConfig.close();
		    fileSshConfig.remove();
		    fileSshConfigTmp.close();
		    fileSshConfigTmp.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
		    fileSshConfigTmp.rename(SSH_CONFIG_FNAME);

		    return;
		}else{
			// file does not exist, so nothing to do
			return;

		}
	}
}
