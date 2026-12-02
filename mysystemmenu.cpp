/*
 * Copyright (C) 2013 BGmot <support@tm-k.com>
 */
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QApplication>
#include <QtGui/QDesktopWidget>
#include <QtGui/QComboBox>
#include <QtGui/QPushButton>
#include <QtGui/QToolButton>
#include <QtGui/QLabel>
#include <QtGui/QVBoxLayout>
#include <QtGui/QHBoxLayout>
#include <QtGui/QFrame>
#include <QtGui/QScrollArea>
#include <QtGui/QShowEvent>

#include "qtermwidget.h"
#include "mysystemmenu.h"
#include "mysettingswindow.h"
#include "settingsitems.h"
#include "uitheme.h"

extern QTermWidget *console;
extern int nKBHeight;   // the virtual keyboard height (main.cpp)

// The card hangs off the right end of the tab strip.  54 = tab strip
// (46 px) + 8 px of air, so the tabs stay readable.
static const int kCardTop  = 54;
static const int kCardPad  = 16;
static const int kCardGap  = 10;
static const int kEntryH   = 92;
static const int kCardW    = 460;
static const int kRadius   = 14;   // the corner radius of the card

// The colour of the card itself.  The scroll area inside it has to use the
// same tone, or the list would show as a lighter rectangle.
static QColor cardColor()
{
	return QColor(18, 24, 29);
}

CMySystemMenu::CMySystemMenu(QWidget *parent) :
QWidget(parent)
{
	wdgSettingsWindow = NULL;
	_quickBox = NULL;
	_quickLayout = NULL;
	_scroll = NULL;
	_fontSize = NULL;
	_history = NULL;
	_scrollBar = NULL;
	_osc52 = NULL;
	_proxy = NULL;
	_summary = NULL;
	setVisible(false);
	setFocusPolicy(Qt::NoFocus);
	// We paint the card ourselves, so no palette fill underneath.
	setAutoFillBackground(false);
	setAttribute(Qt::WA_OpaquePaintEvent, false);
}

// A small drawn icon for a menu row.  The device fonts have no glyph for
// these, so they are painted: sliders for the settings, a prompt for the
// command panel.
static QPixmap drawRowIcon(const QColor &col, bool slider)
{
	QPixmap pm(44, 44);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing, true);
	QPen pen(col);
	pen.setWidth(3);
	pen.setCapStyle(Qt::RoundCap);
	pen.setJoinStyle(Qt::RoundJoin);
	p.setPen(pen);

	if (slider) {
		// Two sliders with knobs.
		p.drawLine(6, 15, 38, 15);
		p.drawLine(6, 29, 38, 29);
		p.setBrush(col);
		p.drawEllipse(QRectF(13, 8, 14, 14));
		p.drawEllipse(QRectF(24, 22, 14, 14));
	} else {
		// A terminal prompt: a bar and a chevron.
		p.drawLine(6, 9, 6, 35);
		p.drawLine(6, 9, 22, 9);
		p.drawLine(6, 35, 22, 35);
		p.drawLine(10, 27, 18, 19);
		p.drawLine(10, 19, 18, 27);
		p.drawLine(24, 28, 38, 28);
	}
	p.end();
	return pm;
}

// One entry of the menu: an icon, a title and a line of detail.
//
// QToolButton can only draw one line of text, so the entry is a push button
// with the three parts laid out inside it.  A QLabel does not take mouse
// presses, so a tap on the icon or on the text still reaches the button.
static QPushButton *makeEntry(QWidget *parent, const char *objectName,
                               const QPixmap &icon, const QString &title,
                               const QString &subtitle)
{
	QPushButton *b = new QPushButton(parent);
	b->setObjectName(QString::fromLatin1(objectName));
	b->setFocusPolicy(Qt::NoFocus);
	b->setText(QString());     // the labels below carry the words
	b->setStyleSheet(QString(
	    "QPushButton { background-color: transparent; border: none;"
	    "  padding: 0px; }"
	    "QPushButton:pressed { background-color: rgba(0, 224, 90, 46);"
	    "  border-radius: 12px; }"));

	QLabel *ico = new QLabel(b);
	ico->setPixmap(icon);
	ico->setFixedSize(44, 44);
	ico->setStyleSheet(QString("QLabel { background: transparent; }"));

	QLabel *t = new QLabel(title, b);
	t->setStyleSheet(QString("QLabel { color: %1; font-size: 26px; }")
	                     .arg(UiTheme::hex(UiTheme::Text)));
	t->setWordWrap(true);
	t->setMinimumWidth(0);

	QLabel *s = new QLabel(subtitle, b);
	s->setStyleSheet(UiTheme::subtitleStyle());
	s->setWordWrap(true);
	s->setMinimumWidth(0);

	QVBoxLayout *text = new QVBoxLayout;
	text->setContentsMargins(0, 0, 0, 0);
	text->setSpacing(2);
	text->addWidget(t);
	text->addWidget(s);

	QHBoxLayout *h = new QHBoxLayout(b);
	h->setContentsMargins(12, 8, 12, 8);
	h->setSpacing(14);
	h->addWidget(ico, 0, Qt::AlignVCenter);
	h->addLayout(text, 1);
	return b;
}

int CMySystemMenu::MenuInit(){
	btnSettings = makeEntry(this, "btnSettings",
	                        drawRowIcon(UiTheme::Text, true),
	                        QString::fromUtf8("设置"),
	                        QString::fromUtf8("少用项与快捷键"));
	btnCmds = makeEntry(this, "btnCmds",
	                    drawRowIcon(UiTheme::Text, false),
	                    QString::fromUtf8("命令 / SSH"),
	                    QString::fromUtf8("常用命令与主机"));

    QMetaObject::connectSlotsByName(this);

    buildQuickRows();
    SetGeometry();

	return 0;
}

// The quick settings, right in the card: the options that are worth
// changing without going to the full page.  They are the same items the
// full page shows (see settingsitems.cpp), so a value cannot disagree
// between the two.
void CMySystemMenu::buildQuickRows(){
	_quickBox = new QWidget(this);
	_quickLayout = new QVBoxLayout(_quickBox);
	_quickLayout->setContentsMargins(0, 0, 0, 0);
	_quickLayout->setSpacing(2);

	QLabel *head = new QLabel(QString::fromUtf8("快捷设置"), _quickBox);
	head->setStyleSheet(UiTheme::sectionStyle());
	_quickLayout->addWidget(head);

	const QList<SettingsItem> items = settingsQuickItems();
	for (int i = 0; i < items.size(); ++i) {
		QWidget *control = NULL;
		// No hint under the label: the card is short on room and the
		// control already shows the value.
		QWidget *row = settingsItemWidgetWithIcon(items.at(i), _quickBox,
		                                          "quick", &control, false);
		settingsRememberRow(&_quickRows, control, items.at(i));
		_quickLayout->addWidget(row);

		// Keep the handles of the three combos and the two switches so the
		// card can refresh them after a change elsewhere.
		if (control != NULL) {
			QComboBox *cb = qobject_cast<QComboBox *>(control);
			QToolButton *tb = qobject_cast<QToolButton *>(control);
			if (cb != NULL) {
				if (items.at(i).key == QLatin1String("FontSize"))
					_fontSize = cb;
				else if (items.at(i).key == QLatin1String("HistorySize"))
					_history = cb;
				else if (items.at(i).key == QLatin1String("ScrollBar"))
					_scrollBar = cb;
			} else if (tb != NULL) {
				if (items.at(i).key == QLatin1String("Osc52Write"))
					_osc52 = tb;
				else if (items.at(i).key == QLatin1String("HttpProxyOn"))
					_proxy = tb;
			}
		}
	}

	// The three combos and the two switches report their change through
	// their own signals; the card maps them back to the item.
	if (_fontSize)
		QObject::connect(_fontSize, SIGNAL(currentIndexChanged(int)),
		                 this, SLOT(onQuickChoice(int)));
	if (_history)
		QObject::connect(_history, SIGNAL(currentIndexChanged(int)),
		                 this, SLOT(onQuickChoice(int)));
	if (_scrollBar)
		QObject::connect(_scrollBar, SIGNAL(currentIndexChanged(int)),
		                 this, SLOT(onQuickChoice(int)));
	if (_osc52)
		QObject::connect(_osc52, SIGNAL(toggled(bool)),
		                 this, SLOT(onQuickToggle(bool)));
	if (_proxy)
		QObject::connect(_proxy, SIGNAL(toggled(bool)),
		                 this, SLOT(onQuickToggle(bool)));

	_summary = new QLabel(_quickBox);
	_summary->setStyleSheet(UiTheme::subtitleStyle());
	_summary->setWordWrap(true);
	_quickLayout->addWidget(_summary);

	// The five rows are taller than the space under the tab strip, so they
	// go into a scroll area.  The bar is the themed one, and the area is
	// painted in the colour of the card so it does not show as a box.
	_scroll = new UiTheme::ScrollPane(this);
	_scroll->setWidgetResizable(true);
	_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	_scroll->setWidget(_quickBox);
	UiTheme::styleScrollArea(_scroll, cardColor());
	_scroll->setBackdrop(cardColor());

	refreshQuickRows();
}

// Read the stored values back into the controls.  Called after a change and
// when the card opens, so the card always shows what is actually in effect.
void CMySystemMenu::refreshQuickRows(){
	for (int i = 0; i < _quickRows.size(); ++i) {
		const SettingsItem &item = _quickRows.at(i).second;
		settingsRefreshControl(item, _quickRows.at(i).first);
	}
	updateSummary();
}

// One line that says what the terminal is set to right now.  It is the
// "current state" the card is asked to show: the controls above carry the
// detail, this line carries the answer at a glance.
void CMySystemMenu::updateSummary(){
	if (_summary == NULL)
		return;

	QStringList bits;
	for (int i = 0; i < _quickRows.size(); ++i) {
		const SettingsItem &item = _quickRows.at(i).second;
		if (item.key == QLatin1String("FontSize"))
			bits << QString::fromUtf8("字体 %1").arg(item.summary());
		else if (item.key == QLatin1String("HistorySize"))
			bits << QString::fromUtf8("缓冲 %1").arg(item.summary());
		else if (item.key == QLatin1String("ScrollBar"))
			bits << QString::fromUtf8("滚动条 %1").arg(item.summary());
	}
	_summary->setText(bits.join(QString::fromUtf8(" · ")));
}

void CMySystemMenu::onQuickChoice(int index)
{
	Q_UNUSED(index);
	QObject *sender = QObject::sender();
	SettingsItem item;
	if (!settingsFindRow(_quickRows, sender, &item))
		return;
	settingsApplyFromControl(item, sender);
	refreshQuickRows();
}

void CMySystemMenu::onQuickToggle(bool on)
{
	Q_UNUSED(on);
	QObject *sender = QObject::sender();
	SettingsItem item;
	if (!settingsFindRow(_quickRows, sender, &item))
		return;
	settingsApplyFromControl(item, sender);
	refreshQuickRows();
}

// True when a global point lands inside the scrolling part of the card.
bool CMySystemMenu::inScrollArea(const QPoint &globalPos) const
{
	if (_scroll == NULL || !_scroll->isVisible())
		return false;
	const QRect r(_scroll->mapToGlobal(QPoint(0, 0)), _scroll->size());
	return r.contains(globalPos);
}

void CMySystemMenu::SetGeometry(){
	QRect r = QApplication::desktop()->screenGeometry(0);
	const int nScreenWidth = r.width();

	// The card hangs off the right end of the tab strip: the gear there opens
	// it (a swipe from the top bezel still works too, see mainWindow::event).
	// It stays BELOW the strip, so the tabs keep working while it is open.
	const int nW = qMin(kCardW, nScreenWidth - 24);

	// The virtual keyboard covers the bottom of the screen, so the card may
	// not grow into it.
	const int nBottom = r.height() - nKBHeight - 8;
	const int nMaxH = qMax(240, nBottom - kCardTop);

	// The two entries always sit at the bottom; the rows above them scroll.
	const int nRowsH = kEntryH;

	this->setGeometry(nScreenWidth - nW - 12, kCardTop, nW, nMaxH);

	const int nInner = nW - kCardPad * 2;
	const int nEntriesTop = height() - kCardPad - nRowsH;

	if (_scroll) {
		_scroll->setGeometry(QRect(kCardPad, kCardPad, nInner,
		                           qMax(90, nEntriesTop - kCardPad - kCardGap)));
	}

	// The two entries sit side by side: the card is short on room, and both
	// of them are one tap away anyway.
	const int nHalf = (nInner - kCardGap) / 2;
	btnSettings->setGeometry(QRect(kCardPad, nEntriesTop, nHalf, kEntryH));
	btnCmds->setGeometry(QRect(kCardPad + nHalf + kCardGap, nEntriesTop,
	                           nInner - nHalf - kCardGap, kEntryH));
}

void CMySystemMenu::showEvent(QShowEvent *)
{
	// The card may have been hidden for a while, and the full settings page
	// can change things while it is away.  Read the values back before it
	// appears, so it never shows a stale number.
	refreshQuickRows();
	SetGeometry();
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
	// Opaque: the scroll area inside the card is opaque too, and a
	// translucent frame around an opaque list would show as a seam.
	p.setBrush(cardColor());
	p.drawPath(path);

	// Accent hairline along the top edge - the same accent the active tab
	// wears, so the card reads as part of the strip.
	p.setPen(QPen(UiTheme::Accent, 2));
	p.drawLine(kRadius, 1, width() - kRadius, 1);
}

void CMySystemMenu::on_btnSettings_clicked(){
	// The full page takes over the screen, so the card steps out of the way.
	hide();
	if (!wdgSettingsWindow){
		wdgSettingsWindow = new CMySettingsWindow((QWidget*)this->parent());
		wdgSettingsWindow->Init();
		wdgSettingsWindow->show();
	}
	return;
}
void CMySystemMenu::on_btnCmds_clicked(){
	hide();
	extern QTermWidget *console;
	if (console)
		console->toggleCommandPanel();
}
