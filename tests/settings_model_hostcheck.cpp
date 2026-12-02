// Host-side check for the shared settings model (settingsitems.cpp).
//
// The quick card and the full settings page both build their rows from one
// list, so a value shown in one is the value shown in the other.  That is
// only true as long as both really go through the model, and this check
// makes sure they do:
//
//   - the quick list and the page list are the same rows, in the same order
//   - every row has a key, a label and a hint
//   - a switch reads its stored value as on/off the same way in both
//   - a value that is not one of the listed choices is still applied
//     (the pinch gesture sets font sizes the list does not have)
//
// The check runs against the real settingsitems.cpp, lifted out verbatim by
// extract_settings_block.py, so it cannot drift from the app either.
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "settings_model_stub.h"

// The globals the model reaches for.
QTermWidget *console = NULL;
CMyMainWindow *mainWindow = NULL;
CSessionTabs *sessionTabs = NULL;
QString gTerminalFontFamily;
int gFontApplies = 0;

// The model itself, lifted verbatim from the app.
#include "settingsitems.inc"

static int g_failures = 0;

static void check(bool ok, const char *what)
{
	if (ok) {
		printf("PASS  %s\n", what);
	} else {
		printf("FAIL  %s\n", what);
		g_failures++;
	}
}

int main()
{
	// The app objects the model writes through.
	static CMyMainWindow win;
	static CSessionTabs tabs;
	mainWindow = &win;

	// ---- the two lists are the same -------------------------------------
	const QList<SettingsItem> quick = settingsQuickItems();
	check(!quick.isEmpty(), "the quick list has rows");
	check(quick.size() == 5, "the quick list has five rows");

	// The keys the two surfaces have in common.
	const char *expectKeys[] = { "FontSize", "HistorySize", "ScrollBar",
	                             "Osc52Write", "HttpProxyOn" };
	for (int i = 0; i < 5; ++i) {
		const SettingsItem it = quick.at(i);
		check(it.key == QString(expectKeys[i]),
		      "quick row order and key");
		check(!it.label.isEmpty(), "quick row has a label");
		check(!it.hint.isEmpty(), "quick row has a hint");
	}

	// The page asks for the rows by key, so it gets the same items.
	for (int i = 0; i < 5; ++i) {
		const SettingsItem byKey = settingsItemForKey(QString(expectKeys[i]));
		check(byKey.key == quick.at(i).key, "the page gets the same row by key");
		check(byKey.label == quick.at(i).label, "the page gets the same label");
		check(byKey.choices == quick.at(i).choices,
		      "the page gets the same choices");
	}

	// A key nobody knows about comes back empty, so a typo in the page
	// cannot silently show an empty row.
	check(settingsItemForKey(QString("NoSuchKey")).key.isEmpty(),
	      "an unknown key yields no row");

	// ---- a switch reads its stored value the same way -------------------
	const SettingsItem osc52 = settingsItemForKey(QString("Osc52Write"));
	const SettingsItem proxy = settingsItemForKey(QString("HttpProxyOn"));

	// Nothing stored yet: the defaults are on for the clipboard and off for
	// the proxy - the same defaults the settings page used.
	check(osc52.currentIndex() == 0, "the clipboard switch defaults to on");
	check(proxy.currentIndex() == 1, "the proxy switch defaults to off");

	// Now store a value and read it back.
	QSettings().setValue(QString("Osc52Write"), 0);
	check(osc52.currentIndex() == 1, "a stored 0 reads as off");
	check(osc52.summary() == QString("关"), "a stored 0 summarises as off");
	QSettings().setValue(QString("Osc52Write"), 1);
	check(osc52.currentIndex() == 0, "a stored 1 reads as on");
	check(osc52.summary() == QString("开"), "a stored 1 summarises as on");

	// ---- a value outside the list is still shown and applied -------------
	// The pinch gesture can set any pixel size, so the stored font size is
	// not always one of the offered ones.  The card must show the value
	// that is really in effect, not the nearest offered one.
	const SettingsItem font = settingsItemForKey(QString("FontSize"));
	QSettings().setValue(QString("FontSize"), 27);
	check(font.currentRawValue() == QString("27"),
	      "an unlisted font size is read as it is");
	check(font.summary() == QString("27 px"),
	      "an unlisted font size summarises with its unit");

	// ...and it is still applied, not snapped to a listed value.
	const int appliesBefore = gFontApplies;
	const bool applied = font.applyValue(QString("27"));
	check(applied, "an unlisted font size is applied");
	check(gFontApplies == appliesBefore + 1,
	      "an unlisted font size reaches the terminal");
	check(win.nFontSize == 27, "an unlisted font size becomes the font size");
	QSettings().remove(QString("FontSize"));

	// A listed value keeps its own label.
	QSettings().setValue(QString("FontSize"), 30);
	check(font.summary() == QString("30 px"),
	      "a listed font size summarises with its label");
	QSettings().remove(QString("FontSize"));

	// ---- the switch and the choice have the same shape ------------------
	check(osc52.choices.size() == 2, "a switch has two stored values");
	check(osc52.choices.at(0) == QString("1"), "a switch stores 1 for on");
	check(osc52.choices.at(1) == QString("0"), "a switch stores 0 for off");
	check(font.choices.size() > 1, "a choice has several stored values");
	check(font.choices.size() == font.labels.size(),
	      "a choice has one label per stored value");

	// ---- the proxy switch reaches the system ---------------------------
	const int proxyReadsBefore = win.proxyReads();
	check(proxy.applyValue(QString("1")), "the proxy switch applies");
	check(win.proxyReads() == proxyReadsBefore + 1,
	      "the proxy switch re-reads the system proxy");
	QSettings().remove(QString("HttpProxyOn"));
	QSettings().remove(QString("Osc52Write"));

	if (g_failures == 0)
		printf("\nall settings-model cases OK\n");
	else
		printf("\n%d settings-model case(s) FAILED\n", g_failures);
	return g_failures == 0 ? 0 : 1;
}
