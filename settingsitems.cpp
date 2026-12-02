/*
 * The settings that both the quick card and the full page show.
 * See settingsitems.h for why the two surfaces share one list.
 */
#include "settingsitems.h"

#include <QtCore/QSettings>
#include <QtGui/QApplication>
#include <QtGui/QComboBox>
#include <QtGui/QFont>
#include <QtGui/QHBoxLayout>
#include <QtGui/QLabel>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QToolButton>
#include <QtGui/QVBoxLayout>
#include <QtGui/QWidget>

#include "qtermwidget.h"
#include "mymainwindow.h"
#include "csessiontabs.h"
#include "uitheme.h"

extern QTermWidget *console;
extern CMyMainWindow *mainWindow;
extern CSessionTabs *sessionTabs;
void bgshellApplyFont();

namespace {

// The keys the two surfaces share with the settings page.
const char *kFontSize   = "FontSize";
const char *kHistory    = "HistorySize";
const char *kScrollBar  = "ScrollBar";
const char *kOsc52      = "Osc52Write";
const char *kProxy      = "HttpProxyOn";

// The font sizes the settings page offers, and the history sizes.
const int kFontSizes[]  = { 18, 22, 26, 30, 34, 38, 42, 46, 50 };
const int kHistorySizes[] = { 500, 1000, 2000, 5000, 10000 };

// The stored value as a string.  QSettings holds these as ints (the rest of
// the app reads them as ints), and toString() on an int QVariant gives the
// digits, so the comparison against the choice list works either way.
QString storedValue(const QString &key, bool *present)
{
	QSettings settings;
	if (!settings.contains(key)) {
		if (present)
			*present = false;
		return QString();
	}
	if (present)
		*present = true;
	return settings.value(key).toString();
}

} // namespace

SettingsItem SettingsItem::choice(const QString &key, const QString &label,
                                 const QString &hint,
                                 const QStringList &choices,
                                 const QStringList &labels,
                                 int fallbackIndex,
                                 const QString &unit)
{
	SettingsItem it;
	it.kind = SettingsChoice;
	it.key = key;
	it.label = label;
	it.hint = hint;
	it.choices = choices;
	it.labels = labels;
	it.fallbackIndex = fallbackIndex;
	it.unit = unit;
	return it;
}

SettingsItem SettingsItem::toggle(const QString &key, const QString &label,
                                 const QString &hint, bool fallbackOn)
{
	SettingsItem it;
	it.kind = SettingsSwitch;
	it.key = key;
	it.label = label;
	it.hint = hint;
	// The stored values are always the same pair, in the same order, so
	// index 0 means "on" whatever the default is.
	it.choices << QString("1") << QString("0");
	it.labels  << QString::fromUtf8("开") << QString::fromUtf8("关");
	it.fallbackIndex = fallbackOn ? 0 : 1;
	return it;
}

int SettingsItem::currentIndex() const
{
	bool present = false;
	const QString v = storedValue(key, &present);
	if (!present)
		return fallbackIndex;
	for (int i = 0; i < choices.size(); ++i) {
		if (choices.at(i) == v)
			return i;
	}
	return fallbackIndex;
}

QString SettingsItem::currentRawValue() const
{
	bool present = false;
	const QString v = storedValue(key, &present);
	if (!present)
		return choices.value(fallbackIndex);
	return v;
}

QString SettingsItem::labelForValue(const QString &value) const
{
	for (int i = 0; i < choices.size(); ++i) {
		if (choices.at(i) == value)
			return labels.value(i);
	}
	// A value that is not in the list (the pinch gesture can set any pixel
	// size): show it with its unit rather than snapping to a listed one.
	if (unit.isEmpty())
		return value;
	return QString::fromUtf8("%1 %2").arg(value, unit);
}

QString SettingsItem::summary() const
{
	if (kind == SettingsSwitch)
		return currentIndex() == 0 ? QString::fromUtf8("开") : QString::fromUtf8("关");
	return labelForValue(currentRawValue());
}

bool SettingsItem::applyToggle(bool on) const
{
	QSettings settings;
	settings.setValue(key, on ? 1 : 0);
	settings.sync();
	return true;
}

bool SettingsItem::applyValue(const QString &value) const
{
	if (kind == SettingsSwitch) {
		// The switch stores 1/0; the choice list uses the same pair.
		const bool on = (value == choices.value(0));
		if (!applyToggle(on))
			return false;
		if (key == QLatin1String(kProxy) && mainWindow)
			mainWindow->ReadAndApplyProxySettings();
		return true;
	}

	// The stored type is an int for these keys, because the rest of the app
	// reads them as ints (mainWindow reads FontSize, uitheme reads
	// ScrollBar).  Keeping the type the same means the two surfaces can
	// never disagree about what is stored.
	if (key == QLatin1String(kFontSize)) {
		// The font size changes the grid, so it takes effect on the running
		// terminal right away - not on the next start.
		const int px = value.toInt();
		if (px <= 0)
			return false;
		if (mainWindow)
			mainWindow->nFontSize = px;
		// bgshellApplyFont() resizes every open tab, not just the active one.
		bgshellApplyFont();
		QSettings settings;
		settings.setValue(key, px);
		settings.sync();
		return true;
	}

	if (key == QLatin1String(kHistory)) {
		const int lines = value.toInt();
		if (lines <= 0)
			return false;
		// Every tab, not just the active one: the other tabs would keep the
		// old buffer until they are closed.
		if (sessionTabs) {
			for (int i = 0; i < sessionTabs->count(); ++i) {
				QTermWidget *t = qobject_cast<QTermWidget *>(sessionTabs->pageAt(i));
				if (t)
					t->setHistorySize(lines);
			}
		} else if (console) {
			console->setHistorySize(lines);
		}
		QSettings settings;
		settings.setValue(key, lines);
		settings.sync();
		return true;
	}

	if (key == QLatin1String(kScrollBar)) {
		const int mode = value.toInt();
		// Live: every bar on screen repaints with the new look.
		UiTheme::setScrollBarMode(UiTheme::ScrollBarMode(mode));
		QSettings settings;
		settings.setValue(key, mode);
		settings.sync();
		return true;
	}

	return false;
}

QList<SettingsItem> settingsQuickItems()
{
	QList<SettingsItem> items;

	QStringList fontSizes, fontLabels;
	for (unsigned i = 0; i < sizeof(kFontSizes)/sizeof(kFontSizes[0]); ++i) {
		fontSizes << QString::number(kFontSizes[i]);
		fontLabels << QString::fromUtf8("%1 px").arg(kFontSizes[i]);
	}
	items << SettingsItem::choice(QLatin1String(kFontSize),
	                              QString::fromUtf8("终端字体大小"),
	                              QString::fromUtf8("也可两指捏合缩放"),
	                              fontSizes, fontLabels, 1,
	                              QString::fromUtf8("px"));

	QStringList histSizes, histLabels;
	for (unsigned i = 0; i < sizeof(kHistorySizes)/sizeof(kHistorySizes[0]); ++i) {
		histSizes << QString::number(kHistorySizes[i]);
		histLabels << QString::fromUtf8("%1 行").arg(kHistorySizes[i]);
	}
	items << SettingsItem::choice(QLatin1String(kHistory),
	                              QString::fromUtf8("回滚缓冲行数"),
	                              QString::fromUtf8("终端保留的历史行数"),
	                              histSizes, histLabels, 2,
	                              QString::fromUtf8("行"));

	QStringList sbModes, sbLabels;
	sbModes << QString::number(int(UiTheme::BarAutoHide))
	        << QString::number(int(UiTheme::BarAlways))
	        << QString::number(int(UiTheme::BarHidden));
	sbLabels << QString::fromUtf8("自动隐藏")
	          << QString::fromUtf8("始终显示")
	          << QString::fromUtf8("完全隐藏");
	items << SettingsItem::choice(QLatin1String(kScrollBar),
	                              QString::fromUtf8("面板滚动条"),
	                              QString::fromUtf8("隐藏后仍可在面板里按住拖动"),
	                              sbModes, sbLabels, 0);

	items << SettingsItem::toggle(QLatin1String(kOsc52),
	                              QString::fromUtf8("远端写入剪贴板"),
	                              QString::fromUtf8("程序用 OSC 52 把文字放进手机剪贴板"),
	                              true);

	items << SettingsItem::toggle(QLatin1String(kProxy),
	                              QString::fromUtf8("HTTP 代理"),
	                              QString::fromUtf8("装在 Work 分区或有严格防火墙时用"),
	                              false);

	return items;
}

// Look up one item by its key, so a surface can place the options it wants
// into the card it wants them in.
SettingsItem settingsItemForKey(const QString &key)
{
	const QList<SettingsItem> items = settingsQuickItems();
	for (int i = 0; i < items.size(); ++i) {
		if (items.at(i).key == key)
			return items.at(i);
	}
	return SettingsItem();
}

// The drawn icon for a row.  The device fonts have no glyph for these, so
// they are painted: a big A for the font size, lines for the history, a
// bar for the scrollbar, a sheet for the clipboard, a globe for the proxy.
QPixmap settingsIconForKey(const QString &key, const QColor &color)
{
	QPixmap pm(44, 44);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing, true);

	QPen pen(color);
	pen.setWidth(3);
	pen.setCapStyle(Qt::RoundCap);
	pen.setJoinStyle(Qt::RoundJoin);
	p.setPen(pen);

	if (key == QLatin1String(kFontSize)) {
		// A capital A, drawn as strokes so no font is needed.
		p.drawLine(10, 36, 22, 8);
		p.drawLine(22, 8, 34, 36);
		p.drawLine(15, 26, 29, 26);
	} else if (key == QLatin1String(kHistory)) {
		// Three lines of scrollback, the bottom one dimmer.
		p.drawLine(8, 14, 36, 14);
		p.drawLine(8, 22, 30, 22);
		p.setPen(QPen(color.darker(160), 3, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(8, 30, 36, 30);
	} else if (key == QLatin1String(kScrollBar)) {
		// A track with a handle in it.
		p.drawRoundedRect(QRectF(15, 6, 14, 32), 7, 7);
		p.setBrush(color);
		p.drawRoundedRect(QRectF(18, 12, 8, 12), 4, 4);
	} else if (key == QLatin1String(kOsc52)) {
		// A sheet of paper with a folded corner.
		p.drawLine(10, 8, 26, 8);
		p.drawLine(26, 8, 34, 16);
		p.drawLine(34, 16, 34, 36);
		p.drawLine(34, 36, 10, 36);
		p.drawLine(10, 36, 10, 8);
		p.drawLine(26, 8, 26, 16);
		p.drawLine(26, 16, 34, 16);
	} else if (key == QLatin1String(kProxy)) {
		// A globe.
		p.drawEllipse(QRectF(8, 8, 28, 28));
		p.drawLine(8, 22, 36, 22);
		p.drawArc(QRectF(8, 8, 28, 28), 60 * 16, 120 * 16);
		p.drawArc(QRectF(8, 8, 28, 28), 240 * 16, 120 * 16);
	}

	p.end();
	return pm;
}

// The control for one row: a checkable button for a switch, a combo box for
// a choice.  Both carry the value, so one change handler works for both.
static QWidget *makeControl(const SettingsItem &item, QWidget *parent,
                            const char *objectNamePrefix, QWidget **controlOut)
{
	QWidget *control = 0;
	if (item.kind == SettingsSwitch) {
		// A switch reads better as a button than as a checkbox: the
		// current state is on the face of it, and a thumb can hit it.
		QToolButton *b = new QToolButton(parent);
		b->setObjectName(QString("%1%2")
		                     .arg(QLatin1String(objectNamePrefix))
		                     .arg(item.key));
		b->setFocusPolicy(Qt::NoFocus);
		b->setCheckable(true);
		b->setChecked(item.currentIndex() == 0);
		b->setText(b->isChecked() ? QString::fromUtf8("开")
		                           : QString::fromUtf8("关"));
		b->setMinimumHeight(58);
		b->setStyleSheet(QString(
		    "QToolButton { background-color: %1; color: %2; font-size: 24px;"
		    "  border: 1px solid %3; border-radius: 14px; padding: 0px 20px; }"
		    "QToolButton:checked { background-color: %4; color: %5;"
		    "  border-color: %4; }")
		    .arg(UiTheme::hex(UiTheme::Surface2))
		    .arg(UiTheme::hex(UiTheme::Text))
		    .arg(UiTheme::hex(UiTheme::Border))
		    .arg(UiTheme::hex(UiTheme::Accent))
		    .arg(UiTheme::hex(UiTheme::AccentInk)));
		control = b;
	} else {
		QComboBox *cb = new QComboBox(parent);
		cb->setObjectName(QString("%1%2")
		                     .arg(QLatin1String(objectNamePrefix))
		                     .arg(item.key));
		cb->setFocusPolicy(Qt::NoFocus);
		cb->setMaxVisibleItems(9);
		for (int i = 0; i < item.labels.size(); ++i)
			cb->addItem(item.labels.at(i), item.choices.at(i));
		settingsSyncCombo(cb, item);
		control = cb;
	}
	if (controlOut)
		*controlOut = control;
	return control;
}

QWidget *settingsItemWidget(const SettingsItem &item,
                            QWidget *parent,
                            const char *objectNamePrefix,
                            QWidget **controlOut,
                            QWidget *extra,
                            bool withHint)
{
	QWidget *w = new QWidget(parent);
	QHBoxLayout *h = new QHBoxLayout(w);
	h->setContentsMargins(0, 4, 0, 4);
	h->setSpacing(16);

	QVBoxLayout *text = new QVBoxLayout;
	text->setContentsMargins(0, 0, 0, 0);
	text->setSpacing(3);

	QLabel *t = new QLabel(item.label, w);
	t->setStyleSheet(QString("QLabel { color: %1; font-size: 25px; }")
	                     .arg(UiTheme::hex(UiTheme::Text)));
	// A label that cannot wrap reports the width of its whole text as its
	// minimum, and a combo box reports the width of its longest item.  Either
	// one alone can make the row wider than the card, and the text then runs
	// out past the rounded border.  Wrapping the text and capping the control
	// keeps every row inside the card.
	t->setWordWrap(true);
	t->setMinimumWidth(0);
	t->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	text->addWidget(t);

	if (withHint && !item.hint.isEmpty()) {
		QLabel *d = new QLabel(item.hint, w);
		d->setWordWrap(true);
		d->setMinimumWidth(0);
		d->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		d->setStyleSheet(UiTheme::subtitleStyle());
		text->addWidget(d);
	}

	h->addLayout(text, 1);

	QWidget *control = makeControl(item, w, objectNamePrefix, controlOut);
	// The combo is wider than the card allows, and a combo that reports its
	// longest item as its minimum pushes the row out past the rounded
	// border.
	QComboBox *cb = qobject_cast<QComboBox *>(control);
	if (cb != NULL) {
		const int cap = qMax(150, QApplication::desktop()->screenGeometry(0).width() * 2 / 5);
		if (cb->maximumWidth() > cap)
			cb->setMaximumWidth(cap);
	}

	if (extra)
		h->addWidget(extra, 0, Qt::AlignVCenter);
	h->addWidget(control, 0, Qt::AlignVCenter);
	return w;
}

// The same row, but with the drawn icon in front of the label.  The card
// uses this: the icon tells the rows apart at a glance, which matters when
// the card is only a few hundred pixels wide.
QWidget *settingsItemWidgetWithIcon(const SettingsItem &item,
                                    QWidget *parent,
                                    const char *objectNamePrefix,
                                    QWidget **controlOut,
                                    bool withHint)
{
	QWidget *w = new QWidget(parent);
	QHBoxLayout *h = new QHBoxLayout(w);
	h->setContentsMargins(0, 4, 0, 4);
	h->setSpacing(14);

	QLabel *icon = new QLabel(w);
	icon->setPixmap(settingsIconForKey(item.key, UiTheme::TextDim));
	icon->setFixedSize(44, 44);
	icon->setStyleSheet(QString("QLabel { background: transparent; }"));
	h->addWidget(icon, 0, Qt::AlignVCenter);

	QVBoxLayout *text = new QVBoxLayout;
	text->setContentsMargins(0, 0, 0, 0);
	text->setSpacing(3);

	QLabel *t = new QLabel(item.label, w);
	t->setStyleSheet(QString("QLabel { color: %1; font-size: 25px; }")
	                     .arg(UiTheme::hex(UiTheme::Text)));
	t->setWordWrap(true);
	t->setMinimumWidth(0);
	t->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	text->addWidget(t);

	if (withHint && !item.hint.isEmpty()) {
		QLabel *d = new QLabel(item.hint, w);
		d->setWordWrap(true);
		d->setMinimumWidth(0);
		d->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		d->setStyleSheet(UiTheme::subtitleStyle());
		text->addWidget(d);
	}
	h->addLayout(text, 1);

	QWidget *control = makeControl(item, w, objectNamePrefix, controlOut);
	QComboBox *cb = qobject_cast<QComboBox *>(control);
	if (cb != NULL) {
		const int cap = qMax(130, QApplication::desktop()->screenGeometry(0).width() / 5);
		if (cb->maximumWidth() > cap)
			cb->setMaximumWidth(cap);
	}
	h->addWidget(control, 0, Qt::AlignVCenter);
	return w;
}

// Make sure the stored value is among the combo's items, and select it.
//
// The list of offered values is fixed, but the stored value does not have to
// be one of them: the pinch gesture can set any pixel size, and that value
// is what the terminal is actually using.  A combo that silently showed the
// nearest offered size would be lying about the current state, so the real
// value is added to the list instead.
//
// The signals are blocked while the combo is put into shape: setCurrentIndex
// reports the change, and the change handler would write the value back and
// call this function again - forever.
void settingsSyncCombo(QComboBox *combo, const SettingsItem &item)
{
	if (combo == NULL)
		return;

	bool present = false;
	QString stored = storedValue(item.key, &present);
	if (!present)
		stored = item.choices.value(item.fallbackIndex);

	const bool blocked = combo->blockSignals(true);

	int idx = -1;
	for (int i = 0; i < combo->count(); ++i) {
		if (combo->itemData(i).toString() == stored) {
			idx = i;
			break;
		}
	}
	if (idx < 0) {
		// The stored value is not one of the offered ones.  Add it, in the
		// right place, so the list still reads in order.
		const int num = stored.toInt();
		int at = combo->count();
		if (num > 0) {
			for (int i = 0; i < combo->count(); ++i) {
				if (combo->itemData(i).toString().toInt() > num) {
					at = i;
					break;
				}
			}
		}
		combo->insertItem(at, item.labelForValue(stored), stored);
		idx = at;
	}
	combo->setCurrentIndex(idx);

	combo->blockSignals(blocked);
}

// Read the new value off a control built by settingsItemWidget() and apply
// it.
//
// The control is either a combo box (its current data is the value) or a
// checkable button (checked means the first choice, "1").  Both surfaces go
// through here, so a change means the same thing in the card and on the
// full page.
bool settingsApplyFromControl(const SettingsItem &item, QObject *control)
{
	QComboBox *cb = qobject_cast<QComboBox *>(control);
	if (cb != NULL) {
		// Qt 4 has no currentData(); the value is the item data.
		const QString value = cb->itemData(cb->currentIndex()).toString();
		if (value.isEmpty())
			return false;
		return item.applyValue(value);
	}

	QToolButton *tb = qobject_cast<QToolButton *>(control);
	if (tb != NULL) {
		if (item.kind != SettingsSwitch)
			return false;
		// The switch stores 1/0; the choice list uses the same pair, with
		// the "on" value first.
		return item.applyValue(tb->isChecked() ? item.choices.value(0)
		                                       : item.choices.value(1));
	}

	return false;
}

// Show the stored value in the control again (after a change elsewhere).
//
// The signals are blocked here for the same reason as in settingsSyncCombo:
// putting the control into shape reports a change, and the change handler
// would write the value back and call this function again.
void settingsRefreshControl(const SettingsItem &item, QObject *control)
{
	QComboBox *cb = qobject_cast<QComboBox *>(control);
	if (cb != NULL) {
		settingsSyncCombo(cb, item);
		return;
	}

	QToolButton *tb = qobject_cast<QToolButton *>(control);
	if (tb != NULL && item.kind == SettingsSwitch) {
		const bool on = (item.currentIndex() == 0);
		const bool blocked = tb->blockSignals(true);
		tb->setChecked(on);
		tb->setText(on ? QString::fromUtf8("开") : QString::fromUtf8("关"));
		tb->blockSignals(blocked);
	}
}

void settingsRememberRow(SettingsRows *rows, QObject *control,
                         const SettingsItem &item)
{
	if (rows == NULL || control == NULL)
		return;
	rows->append(qMakePair(control, item));
}

bool settingsFindRow(const SettingsRows &rows, QObject *sender,
                      SettingsItem *out)
{
	for (int i = 0; i < rows.size(); ++i) {
		if (rows.at(i).first == sender) {
			if (out)
				*out = rows.at(i).second;
			return true;
		}
	}
	return false;
}
