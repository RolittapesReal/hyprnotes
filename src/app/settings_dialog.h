#pragma once
#include "controller.h"
#include <QDialog>
#include <QPointer>

class QDragEnterEvent;
class QDropEvent;
class QResizeEvent;
class QCloseEvent;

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

// Settings are edited locally and committed only when Apply is pressed.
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
public slots:
    void reject() override;
public:
    QTableWidget *keysTable() const { return m_keys; }
    QLineEdit *folderEdit() const { return m_folder; }
    QComboBox *themeBox() const { return m_theme; }
    QPushButton *removeThemeButton() const { return m_removeTheme; }
    QPushButton *applyButton() const { return m_apply; }
    QPushButton *discardButton() const { return m_discard; }
    QPushButton *resetButton() const { return m_reset; }
    QCheckBox *assistantsReadBox() const { return m_assistantsRead; }
    QLabel *assistantsStatusLabel() const { return m_assistantsStatus; }
    QString note() const;
    bool importThemeFile(const QString &path);     // import + stage selection; takes effect on Apply
    bool exportThemeTo(const QString &path);       // exports the selected theme
    bool removeSelectedTheme();                    // protects applied themes; removal stages a safe fallback
protected:
    bool event(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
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
    void updateDraftState();
    void restoreDraft(const hn::theme::Settings &settings);
    void discardDraftChanges();
    void stageCurrentWidgetValues();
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
    hn::theme::Settings m_baseline, m_draft;
    bool m_draftDirty = false;
    QString m_baselineFolderText, m_draftFolderText;
    bool m_baselineReadAccess = false, m_baselineWriteAccess = false;
    bool m_draftReadAccess = false, m_draftWriteAccess = false;
    bool m_accessStatusKnown = false, m_lastEffectiveReadAccess = false, m_lastEffectiveWriteAccess = false;
    bool m_readRevocationRetry = false, m_writeRevocationRetry = false;
    bool m_unsavedReadRevocation = false, m_unsavedWriteRevocation = false;
    bool m_baselineAutostart = false, m_draftAutostart = false;
    QPushButton *m_apply = nullptr, *m_discard = nullptr, *m_reset = nullptr;
    QCheckBox *m_assistantsRead = nullptr;
    QCheckBox *m_assistantsWrite = nullptr;
    QLabel *m_assistantsLibrary = nullptr;
    QLabel *m_assistantsStatus = nullptr;
    QPlainTextEdit *m_assistantsConfig = nullptr;
    QPlainTextEdit *m_assistantsInstructions = nullptr;
    QTableWidget *m_keys;
    QTabWidget *m_tabs;
    QComboBox *m_pageSelector = nullptr;
    QLabel *m_title = nullptr;
    QListWidget *m_pageNavigation = nullptr;
    QWidget *m_navigationWell = nullptr;
    PluginsPage *m_pluginsPage;
    QPointer<QScreen> m_screen;
    QMetaObject::Connection m_screenGeometryConnection;
    bool m_fittingScreen = false;
    bool m_loading = true;
    bool m_keysResizePending = false;
    bool m_pageNavigationPending = false;
};

} // namespace hn::app
