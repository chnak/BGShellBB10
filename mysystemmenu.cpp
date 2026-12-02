/*
 * Copyright (C) 2013 BGmot <support@tm-k.com>
 */
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QApplication>
#include <QtGui/QDesktopWidget>
#include <QtGui/QToolButton>
#include <QtGui/QLabel>
#include <QtGui/QVBoxLayout>
#include <QtGui/QHBoxLayout>

#include "mysystemmenu.h"
#include "uitheme.h"

// The menu drops out of the gear, so it sits right under the strip.
static const int kMenuTop  = 54;
static const int kMenuPad  = 10;
static const int kRowH     = 76;
static const int kMenuGap  = 8;
static const int kMenuW    = 300;
static const int kRadius   = 14;

// A small drawn icon for a menu row.  The device fonts have no glyph for
// these, so they are painted: sliders for the settings, a list for the
// common commands.
static QPixmap drawRowIcon(const QColor &col, bool sliders)
{
	QPixmap pm(40, 40);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing, true);
	QPen pen(col);
	pen.setWidth(3);
	pen.setCapStyle(Qt::RoundCap);
	pen.setJoinStyle(Qt::RoundJoin);
	p.setPen(pen);

	if (sliders) {
		// Two sliders with knobs.
		p.drawLine(5, 13, 35, 13);
		p.drawLine(5, 27, 35, 27);
		p.setBrush(col);
		p.drawEllipse(QRectF(12, 6, 14, 14));
		p.drawEllipse(QRectF(22, 20, 14, 14));
	} else {
		// A list of lines: three rows, the first one filled.
		p.drawLine(6, 8, 34, 8);
		p.drawLine(6, 20, 34, 20);
		p.drawLine(6, 32, 26, 32);
		p.setBrush(col);
		p.drawEllipse(QRectF(4, 4, 8, 8));
	}
	p.end();
	return pm;
}

// One entry of the menu: an icon and a title.
static QToolButton *makeEntry(QWidget *parent, const char *objectName,
                              const QPixmap &icon, const QString &title)
{
	QToolButton *b = new QToolButton(parent);
	b->setObjectName(QString::fromLatin1(objectName));
	b->setFocusPolicy(Qt::NoFocus);
	b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	b->setIcon(icon);
	b->setIconSize(QSize(40, 40));
	b->setText(title);
	b->setMinimumHeight(kRowH);
	// The title sits next to the icon; the button itself is the tap target.
	b->setStyleSheet(QString(
	    "QToolButton { background-color: transparent; border: none;"
	    "  color: %1; font-size: 27px; text-align: left;"
	    "  padding: 0px 10px 0px 14px; }"
	    "QToolButton:pressed { background-color: rgba(0, 224, 90, 46);"
	    "  border-radius: 12px; }").arg(UiTheme::hex(UiTheme::Text)));
	return b;
}

CMySystemMenu::CMySystemMenu(QWidget *parent) :
QWidget(parent)
{
	btnSettings = NULL;
	btnCommon = NULL;
	setVisible(false);
	setFocusPolicy(Qt::NoFocus);
	// We paint the card ourselves, so no palette fill underneath.
	setAutoFillBackground(false);
	setAttribute(Qt::WA_OpaquePaintEvent, false);
}

int CMySystemMenu::MenuInit(){
	btnSettings = makeEntry(this, "btnSettings",
	                       drawRowIcon(UiTheme::Text, true),
	                       QString::fromUtf8("设置"));
	btnCommon = makeEntry(this, "btnCommon",
	                      drawRowIcon(UiTheme::Text, false),
	                      QString::fromUtf8("常用"));

	QObject::connect(btnSettings, SIGNAL(clicked()), this, SIGNAL(settingsRequested()));
	QObject::connect(btnCommon,   SIGNAL(clicked()), this, SIGNAL(commonRequested()));

    QMetaObject::connectSlotsByName(this);

    SetGeometry();

	return 0;
}

void CMySystemMenu::SetGeometry(){
	QRect r = QApplication::desktop()->screenGeometry(0);
	const int nScreenWidth = r.width();

	// The menu hangs off the right end of the tab strip, right under the
	// gear that opened it.
	const int nW = qMin(kMenuW, nScreenWidth - 24);
	const int nH = kMenuPad * 2 + kRowH * 2 + kMenuGap;

	this->setGeometry(nScreenWidth - nW - 12, kMenuTop, nW, nH);

	const int nInner = nW - kMenuPad * 2;
	btnSettings->setGeometry(QRect(kMenuPad, kMenuPad, nInner, kRowH));
	btnCommon->setGeometry(QRect(kMenuPad, kMenuPad + kRowH + kMenuGap, nInner, kRowH));
}

void CMySystemMenu::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);

	// A floating card, so the terminal under it keeps showing through at the
	// rounded corners instead of a grey rectangle.
	QPainterPath path;
	path.addRoundedRect(QRectF(0.5, 0.5, width() - 1, height() - 1),
	                    kRadius, kRadius);
	p.setPen(QPen(UiTheme::Border, 1));
	p.setBrush(QColor(18, 24, 29, 248));
	p.drawPath(path);

	// Accent hairline along the top edge - the same accent the active tab
	// wears, so the menu reads as part of the strip.
	p.setPen(QPen(UiTheme::Accent, 2));
	p.drawLine(kRadius, 1, width() - kRadius, 1);

	// Divider between the two entries.
	p.setPen(QPen(QColor(43, 53, 64, 200), 1));
	const int y = kMenuPad + kRowH + kMenuGap / 2;
	p.drawLine(16, y, width() - 16, y);
}
