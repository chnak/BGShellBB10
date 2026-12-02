// Minimal stand-ins for the few Qt types the settings model uses.
//
// The BB10 build needs the QNX/qcc toolchain and the Qt4 headers, which a
// normal dev box does not have.  To still be able to exercise the model on
// the host, these tiny replacements stand in for QString, QStringList,
// QSettings, QList and the handful of app objects the model touches.  They
// behave like the Qt4 originals for everything the model does with them (and
// nothing else).
#ifndef SETTINGS_MODEL_STUB_H
#define SETTINGS_MODEL_STUB_H

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>

// ---- QString -----------------------------------------------------------
class QLatin1String;

class QString
{
public:
	QString() {}
	QString(const char *s) : _s(s ? s : "") {}
	QString(const std::string &s) : _s(s) {}

	static QString fromUtf8(const char *s) { return QString(s); }
	static QString number(int n)
	{
		char buf[32];
		snprintf(buf, sizeof buf, "%d", n);
		return QString(buf);
	}

	bool isEmpty() const { return _s.empty(); }
	int toInt() const { return atoi(_s.c_str()); }
	std::string utf8() const { return _s; }
	QString toString() const { return *this; }

	// "%1" / "%2" substitution, in order.
	QString arg(const QString &a) const { return replace("%1", a); }
	QString arg(const QString &a, const QString &b) const
	{
		return replace("%1", a).replace("%2", b);
	}
	QString arg(int a) const { return arg(QString::number(a)); }

	bool operator==(const QString &o) const { return _s == o._s; }
	bool operator!=(const QString &o) const { return _s != o._s; }
	bool operator<(const QString &o) const { return _s < o._s; }

private:
	QString replace(const char *ph, const QString &v) const
	{
		std::string out;
		std::string::size_type pos = 0;
		for (;;) {
			std::string::size_type hit = _s.find(ph, pos);
			if (hit == std::string::npos) {
				out += _s.substr(pos);
				break;
			}
			out += _s.substr(pos, hit - pos);
			out += v._s;
			pos = hit + strlen(ph);
		}
		return QString(out);
	}

	std::string _s;
};

// ---- QLatin1String -----------------------------------------------------
// A Latin-1 string: the model uses it only to compare a key against a
// constant, so it behaves like the QString it stands for.
class QLatin1String
{
public:
	QLatin1String() {}
	QLatin1String(const char *s) : _s(s ? s : "") {}

	QString toString() const { return QString(_s); }
	std::string utf8() const { return _s; }

	operator QString() const { return QString(_s); }

	bool operator==(const QString &o) const { return _s == o.utf8(); }
	bool operator==(const QLatin1String &o) const { return _s == o._s; }

private:
	std::string _s;
};

// The model compares a key (a QString) against a constant (a QLatin1String).
inline bool operator==(const QString &a, const QLatin1String &b)
{
	return a.utf8() == b.utf8();
}

// ---- QStringList -------------------------------------------------------
class QStringList
{
public:
	QStringList() {}

	QStringList &operator<<(const QString &s) { _v.push_back(s); return *this; }

	int size() const { return (int)_v.size(); }
	bool isEmpty() const { return _v.empty(); }
	QString at(int i) const { return _v.at(i); }
	QString value(int i) const { return (i < (int)_v.size()) ? _v.at(i) : QString(); }
	bool contains(const QString &s) const
	{
		for (size_t i = 0; i < _v.size(); ++i)
			if (_v[i] == s)
				return true;
		return false;
	}
	bool operator==(const QStringList &o) const { return _v == o._v; }

private:
	std::vector<QString> _v;
};

// ---- QList / QPair -----------------------------------------------------
template <typename A, typename B>
class QPair
{
public:
	QPair() {}
	QPair(const A &a, const B &b) : _a(a), _b(b) {}
	const A &first() const { return _a; }
	const B &second() const { return _b; }
private:
	A _a;
	B _b;
};

template <typename T>
class QList
{
public:
	QList() {}

	QList &operator<<(const T &v) { _v.push_back(v); return *this; }

	int size() const { return (int)_v.size(); }
	bool isEmpty() const { return _v.empty(); }
	T at(int i) const { return _v.at(i); }
	T value(int i) const { return (i < (int)_v.size()) ? _v.at(i) : T(); }
	bool contains(const T &v) const
	{
		for (size_t i = 0; i < _v.size(); ++i)
			if (_v[i] == v)
				return true;
		return false;
	}

private:
	std::vector<T> _v;
};

// ---- QSettings ---------------------------------------------------------
// One global store, so a test can set a value and read it back.
class QSettings
{
public:
	static std::map<std::string, std::string> &store()
	{
		static std::map<std::string, std::string> s;
		return s;
	}

	bool contains(const QString &key) const
	{
		return store().count(key.utf8()) > 0;
	}

	QString value(const QString &key) const
	{
		std::map<std::string, std::string>::const_iterator it =
		    store().find(key.utf8());
		return (it == store().end()) ? QString() : QString(it->second);
	}

	QString value(const QString &key, const QString &def) const
	{
		if (contains(key))
			return value(key);
		return def;
	}

	int value(const QString &key, int def) const
	{
		if (contains(key))
			return value(key).toInt();
		return def;
	}

	void setValue(const QString &key, const QString &v)
	{
		store()[key.utf8()] = v.utf8();
	}
	void setValue(const QString &key, int v)
	{
		store()[key.utf8()] = QString::number(v).utf8();
	}
	void remove(const QString &key) { store().erase(key.utf8()); }
	void sync() {}
};

// ---- the app objects the model reaches for ------------------------------
class QObject
{
public:
	virtual ~QObject() {}
};

// Qt's qobject_cast in the pointer form: qobject_cast<QTermWidget *>(obj).
// The template argument is the target pointer type, exactly as in Qt.
template <typename T>
T qobject_cast(QObject *o) { return dynamic_cast<T>(o); }

class QWidget : public QObject
{
public:
	virtual ~QWidget() {}
};

class QTermWidget : public QWidget
{
public:
	void setHistorySize(int lines) { _history = lines; }
	int historySize() const { return _history; }
private:
	int _history = 0;
};

class CSessionTabs
{
public:
	int count() const { return (int)_pages.size(); }
	QWidget *pageAt(int i) const { return _pages.at(i); }
	void addPage(QWidget *w) { _pages.push_back(w); }
private:
	std::vector<QWidget *> _pages;
};

// The main window: the model writes the font size into it and asks it to
// re-read the system proxy.
class CMyMainWindow
{
public:
	int nFontSize = 22;
	void ReadAndApplyProxySettings() { _proxyReads++; }
	int proxyReads() const { return _proxyReads; }
private:
	int _proxyReads = 0;
};

// The theme: the model only asks it to change the scroll bar mode.
namespace UiTheme {
enum ScrollBarMode {
	BarAlways   = 0,
	BarAutoHide = 1,
	BarHidden   = 2
};
inline int &lastScrollBarMode() { static int m = BarAutoHide; return m; }
inline void setScrollBarMode(ScrollBarMode mode) { lastScrollBarMode() = mode; }
}

// The globals the model uses.
extern QTermWidget *console;
extern CMyMainWindow *mainWindow;
extern CSessionTabs *sessionTabs;
extern QString gTerminalFontFamily;

// The font is applied to every open tab.
extern int gFontApplies;
inline void bgshellApplyFont() { gFontApplies++; }

#endif // SETTINGS_MODEL_STUB_H
