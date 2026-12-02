/*
 * The settings, as a page of the tab strip.
 *
 * It used to be a full screen window that covered the terminal.  It is a tab
 * now, so the user can flip between a shell and the settings without losing
 * either, and the tab strip keeps showing what is open.
 *
 * Copyright (C) 2013 BGmot <support@tm-k.com>
 */
#ifndef SETTINGSPAGE_H
#define SETTINGSPAGE_H
#include <QtGui/QWidget>
#include <QtGui/QCheckBox>
#include <QtGui/QLabel>
#include <QtGui/QToolButton>
#include "settingsitems.h"

class QListWidget;
class QListWidgetItem;
class QLineEdit;
class QVBoxLayout;

class CSettingsPage : public QWidget
{
	Q_OBJECT

public:
    explicit CSettingsPage(QWidget *parent = 0);
    int Init();

    QLabel *lblFontSample;
    QToolButton *btnClose;

signals:
    /** The user asked to close this page. */
    void closeRequested();

protected:
    void paintEvent(QPaintEvent *event);

private slots:
    void on_cbSshClient_currentIndexChanged(const QString &);
    void on_btnClose_clicked();
    // A row that the quick card shows too changed here.
    void onSharedChoice(int index);
    void onSharedToggle(bool on);
    void onKeyBarAction();          // add / update / delete / reset
    void onKeyBarChecked(QListWidgetItem *item);   // tick toggled
    void onKeyBarToggled(bool on);
    void onKeyBarPicked(QListWidgetItem *item);

private:
    // Build one of the rows that the quick card also shows.  The widget and
    // the change handling come from settingsitems, so the two surfaces show
    // and change the same value.
    QWidget *addSharedRow(QWidget *parent, QVBoxLayout *body,
                          const QString &key, QWidget *extra = 0);
    void refreshAfterChange(const SettingsItem &item);

    void buildKeyBarCard(QWidget *parent, QVBoxLayout *col);
    void keyBarReload();            // QSettings -> list
    void keyBarStore();             // list -> QSettings + live terminal
    void keyBarFillEditor(int row);

    QListWidget *kbList;
    QLineEdit   *kbLabel;
    QLineEdit   *kbPayload;
    QCheckBox   *kbEnabled;
    SettingsRows _rows;             // control -> item, for the shared rows
};

#endif
