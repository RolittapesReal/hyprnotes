#pragma once
#include "controller.h"
#include <QDialog>
#include <QPointer>

class QDragEnterEvent;
class QDropEvent;
class QResizeEvent;

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTabBar;
class QScreen;
class QShowEvent;
class QPlainTextEdit;
class QVBoxLayout;
class QListWidget;

namespace hn::app {

class PluginsPage;

// Returns the chosen folder, or empty on dismissal; the controller then persists the suggested default.
QString runFirstRunDialog(const QString &suggested);
QString firstRunFolderError(const QString &path);

// Live-applying settings: every change is validated, saved atomically and applied through the controller.
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(AppController *c, QWidget *parent = nullptr);
    QComboBox *schemeBox() const { return m_scheme; }
    QSpinBox *fontSpin() const { return m_font; }
    QCheckBox *trayBox() const { return m_tray; }
    QCheckBox *autostartBox() const { return m_autostart; }
    QCheckBox *motionBox() const { return m_motion; }
    static constexpr int kPluginsTab = 3;
    static constexpr int kKeysTab = 4;
    static constexpr int kAssistantsTab = 5;
    PluginsPage *pluginsPage() const { return m_pluginsPage; }
    QTabWidget *tabs() const { return m_tabs; }
    void showTab(int i);
    QTableWidget *keysTable() const { return m_keys; }
    QLineEdit *folderEdit() const { return m_folder; }
    QComboBox *themeBox() const { return m_theme; }
    QPushButton *removeThemeButton() const { return m_removeTheme; }
    QCheckBox *assistantsReadBox() const { return m_assistantsRead; }
    QLabel *assistantsStatusLabel() const { return m_assistantsStatus; }
    QString note() const;
    bool importThemeFile(const QString &path);     // import + select + apply; result shown in the note line
    bool exportThemeTo(const QString &path);       // exports the selected theme
    bool removeSelectedTheme();                    // user themes only; falls back to modernist
protected:
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;
private:
    void buildSmartFormattingControls(QVBoxLayout *layout, QWidget *parent);
    void refreshSmartFormattingControls();
    void saveSmartFormatting(const hn::theme::SmartFormatting &settings);
    QComboBox *m_smartMode = nullptr;
    QListWidget *m_smartRules = nullptr;
    void apply(bool fontEdited = false);
    void syncAppearanceFromController();
    void resizeKeyRows();
    void showNote(const QString &message);
    bool eventFilter(QObject *watched, QEvent *event) override;
    void refreshThemes(const QString &select);
    void fitAvailableScreen();
    void updatePageNavigation();
    void refreshAssistantsAccess();
    QString readAccessErrorText(ReadError error) const;
    QString writeAccessErrorText(ReadError error) const;
    QWidget *tabAppearance(), *tabNotes(), *tabBehavior(), *tabKeys(), *tabAssistants();
    AppController *m_c;
    QComboBox *m_scheme, *m_theme;
    QPushButton *m_removeTheme;
    QSpinBox *m_font;
    QCheckBox *m_motion, *m_tray, *m_autostart;
    QLineEdit *m_folder;
    QLabel *m_note;
    QCheckBox *m_assistantsRead = nullptr;
    QCheckBox *m_assistantsWrite = nullptr;
    QLabel *m_assistantsLibrary = nullptr;
    QLabel *m_assistantsStatus = nullptr;
    QPlainTextEdit *m_assistantsConfig = nullptr;
    QPlainTextEdit *m_assistantsInstructions = nullptr;
    QTableWidget *m_keys;
    QTabWidget *m_tabs;
    QComboBox *m_pageSelector = nullptr;
    PluginsPage *m_pluginsPage;
    QPointer<QScreen> m_screen;
    QMetaObject::Connection m_screenGeometryConnection;
    bool m_fittingScreen = false;
    bool m_loading = true;
    bool m_keysResizePending = false;
    bool m_pageNavigationPending = false;
};

} // namespace hn::app
