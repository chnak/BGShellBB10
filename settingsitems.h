/*
 * The settings that both the quick card and the full page show.
 *
 * Two surfaces need the same handful of options: the card that opens from
 * the gear in the tab strip, and the full settings page.  If each one read
 * QSettings and applied changes on its own, they would drift - the card
 * would show a stale value, or a toggle would only work in one of them.
 *
 * So the options live here once: a row knows its key, its label, its hint,
 * how to read the current value and how to apply a new one.  Both surfaces
 * build their rows from this list and change them through the helpers at the
 * bottom of this file, so a value shown in the card is the value the page
 * shows.
 *
 * "Apply" means "make it effective right now", not just "write it down":
 * the font size and the history size change the running terminal, the
 * scrollbar mode repaints every bar, and the proxy has to be re-read from
 * the system.
 */
#ifndef SETTINGSITEMS_H
#define SETTINGSITEMS_H

#include <QtCore/QList>
#include <QtCore/QPair>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtGui/QColor>
#include <QtGui/QPixmap>

class QObject;
class QWidget;
class QComboBox;

// How a setting stores itself and how it changes the running app.
enum SettingsKind {
    SettingsChoice,   // pick one of a fixed set of values
    SettingsSwitch    // on / off
};

class SettingsItem
{
public:
	SettingsItem() : kind(SettingsChoice), fallbackIndex(0) {}

	// A row with a fixed set of choices (font size, history size, ...).
	static SettingsItem choice(const QString &key, const QString &label,
	                           const QString &hint,
	                           const QStringList &choices,
	                           const QStringList &labels,
	                           int fallbackIndex,
	                           const QString &unit = QString());

	// An on / off row.
	static SettingsItem toggle(const QString &key, const QString &label,
	                           const QString &hint, bool fallbackOn);

	SettingsKind kind;
	QString  key;
	QString  label;
	QString  hint;
	QStringList choices;   // stored values
	QStringList labels;    // what the user reads
	QString  unit;         // "px", "行" - the unit of the value
	int      fallbackIndex;

	// The stored value, or the fallback when nothing is stored yet.
	int  currentIndex() const;

	// The stored value as it is, even when it is not one of the listed
	// choices (the pinch gesture sets font sizes the list does not have).
	QString currentRawValue() const;

	// Write the value and make it effective.  Returns false when the value
	// could not be applied (the caller can then leave the UI alone).
	//
	// A value that is not in the choice list is still applied - the pinch
	// gesture sets font sizes that the list does not have.
	bool applyValue(const QString &value) const;
	bool applyToggle(bool on) const;

	// A one-line summary of the current state, for the menu rows.
	QString summary() const;

	// The label a value gets, even when it is not one of the listed ones.
	QString labelForValue(const QString &value) const;
};

// Every option the quick card offers, in display order.  The full settings
// page shows the same options (plus the ones that need room, like the key
// strip editor).
QList<SettingsItem> settingsQuickItems();

// One option by its key, so a surface can put the rows it wants into the
// card it wants them in.
SettingsItem settingsItemForKey(const QString &key);

// The drawn icon for a row.  The device fonts have no glyph for these, so
// they are painted.
QPixmap settingsIconForKey(const QString &key, const QColor &color);

// Build the widget for one row: the icon on the left, the label and its
// hint in the middle, the control on the right.
//
// `controlOut` receives the control itself (a combo box or a checkable
// button) so the caller can wire its change signal - Qt 4 has no way to
// connect a signal to a lambda, and the caller owns a slot anyway.
//
// `extra` is an optional widget shown just left of the control (the settings
// page uses it for the font sample).  `withHint` switches the little grey
// explanation line off - the card is short on room and the control already
// shows the value.
QWidget *settingsItemWidget(const SettingsItem &item,
                            QWidget *parent,
                            const char *objectNamePrefix,
                            QWidget **controlOut,
                            QWidget *extra = 0,
                            bool withHint = true);

// The same row, but with the drawn icon in front of the label.  The card
// uses this: the icon tells the rows apart at a glance, which matters when
// the card is only a few hundred pixels wide.
QWidget *settingsItemWidgetWithIcon(const SettingsItem &item,
                                    QWidget *parent,
                                    const char *objectNamePrefix,
                                    QWidget **controlOut,
                                    bool withHint = true);

// Make sure the stored value is among the combo's items, and select it.
//
// The list of offered values is fixed, but the stored value does not have to
// be one of them: the pinch gesture can set any pixel size, and that value
// is what the terminal is actually using.  A combo that silently showed the
// nearest offered size would be lying about the current state.
void settingsSyncCombo(QComboBox *combo, const SettingsItem &item);

// Read the new value off a control built by settingsItemWidget() and apply
// it.  This is the one place a change turns into an effect, so the card and
// the page cannot behave differently.
bool settingsApplyFromControl(const SettingsItem &item, QObject *control);

// Show the stored value in the control again (after a change elsewhere).
void settingsRefreshControl(const SettingsItem &item, QObject *control);

// Remember a row so a change signal can find its item again.  Qt 4 has no
// sender() lookup by value, so the caller keeps the map.
typedef QList<QPair<QObject *, SettingsItem> > SettingsRows;

void settingsRememberRow(SettingsRows *rows, QObject *control,
                         const SettingsItem &item);

// Find the item a control belongs to.  False when the control is unknown.
bool settingsFindRow(const SettingsRows &rows, QObject *sender,
                      SettingsItem *out);

#endif /* SETTINGSITEMS_H */
