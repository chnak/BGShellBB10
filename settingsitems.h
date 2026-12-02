/*
 * The settings, defined once.
 *
 * The settings page (a tab of its own, opened from the gear) shows these
 * rows.  Each row knows its key, its label, its hint, how to read the
 * current value and how to apply a new one, so the page only has to lay the
 * rows out and connect them.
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

	// A one-line summary of the current state.
	QString summary() const;

	// The label a value gets, even when it is not one of the listed ones.
	QString labelForValue(const QString &value) const;
};

// Every option, in display order.
QList<SettingsItem> settingsItems();

// One option by its key, so a surface can put the rows it wants where it
// wants them.
SettingsItem settingsItemForKey(const QString &key);

// Build the widget for one row: the label on the left, the control on the
// right.
//
// `controlOut` receives the control itself (a combo box or a checkable
// button) so the caller can wire its change signal - Qt 4 has no way to
// connect a signal to a lambda, and the caller owns a slot anyway.
//
// `extra` is an optional widget shown just left of the control (the settings
// page uses it for the font sample).
QWidget *settingsItemWidget(const SettingsItem &item,
                            QWidget *parent,
                            const char *objectNamePrefix,
                            QWidget **controlOut,
                            QWidget *extra = 0);

// Make sure the stored value is among the combo's items, and select it.
//
// The list of offered values is fixed, but the stored value does not have to
// be one of them: the pinch gesture can set any pixel size, and that value
// is what the terminal is actually using.  A combo that silently showed the
// nearest offered size would be lying about the current state.
void settingsSyncCombo(QComboBox *combo, const SettingsItem &item);

// Read the new value off a control built by settingsItemWidget() and apply
// it.  This is the one place a change turns into an effect.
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
