#include <algorithm>
#include <cmath>
#include <hn/theme/theme.h>
#include <QApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPalette>
#include <QStyleFactory>
#include <QTemporaryDir>
#include "config.h"
#include "builtin_themes.h"
#include <hn/theme/theme_io.h>

static void registerBundledFonts() {
    if (!qGuiApp) return;
    static const bool registered = [] {
        Q_INIT_RESOURCE(hyprnotes_fonts);
        QFontDatabase::addApplicationFont(QStringLiteral(":/hn/fonts/DMSans-Variable.ttf"));
        QFontDatabase::addApplicationFont(QStringLiteral(":/hn/fonts/DMSans-Italic-Variable.ttf"));
        return true;
    }();
    Q_UNUSED(registered);
}

namespace hn::theme {
namespace {
QString g_error;

QString pickFamily(const QStringList &prefs, const QString &fallback) {
    if (!qGuiApp) return prefs.first();
    registerBundledFonts();
    const QStringList have = QFontDatabase::families();
    for (const auto &p : prefs) if (have.contains(p)) return p;
    return fallback;
}

Theme modernist(bool dark) {
    Theme t;
    t.dark = dark;
    auto c = [](const char *h) { return QColor(QLatin1String(h)); };
    if (dark) {
        t.bg = c("#161618"); t.surface = c("#252527"); t.text = c("#ECECEE"); t.muted = c("#B0B0B5");
        t.accent = c("#E89F8A"); t.accentText = c("#161618"); t.border = c("#757578");
        t.danger = c("#FF7A6B"); t.success = c("#5FBF7A"); t.selection = c("#403332");
        const char *n[6] = {"#E5533D", "#4F7FD9", "#E8B923", "#4FA36A", "#686660", "#D8D5CC"};
        for (int i = 0; i < 6; ++i) t.noteAccent[i] = c(n[i]);
    } else {
        t.bg = c("#EAE8E1"); t.surface = c("#FFFEFB"); t.text = c("#282A25"); t.muted = c("#66695F");
        t.accent = c("#AC4936"); t.accentText = c("#FFFFFF"); t.border = c("#8C8980");
        t.danger = c("#B3261E"); t.success = c("#1D7439"); t.selection = c("#EEE4DE");
        const char *n[6] = {"#D92E18", "#1F4FB5", "#996F00", "#2E8B57", "#111111", "#777777"};
        for (int i = 0; i < 6; ++i) t.noteAccent[i] = c(n[i]);
    }
    t.padding = 16;   // 8px grid; header text in the organizer aligns with the editor text edge
    t.radius = 4;
    t.fontFamily = pickFamily({"DM Sans", "Inter", "Noto Sans"}, "sans-serif");
    t.monoFamily = pickFamily({"JetBrains Mono"}, "monospace");
    return t;
}

bool color(const QJsonObject &o, const char *k, QColor &dst, QString &err) {
    if (!o.contains(k)) return true;
    const QString s = o[k].toString();
    const QColor c(s);
    if (!o[k].isString() || !s.startsWith('#') || !c.isValid()) { err = QString("token \"%1\": invalid color").arg(k); return false; }
    dst = c;
    return true;
}

bool applyTokens(const QJsonObject &o, Theme &t, QString &err) {
    struct { const char *k; QColor *d; } cs[] = {{"bg", &t.bg}, {"surface", &t.surface}, {"text", &t.text}, {"muted", &t.muted},
        {"accent", &t.accent}, {"accentText", &t.accentText}, {"border", &t.border}, {"danger", &t.danger},
        {"success", &t.success}, {"selection", &t.selection}};
    for (auto &e : cs) if (!color(o, e.k, *e.d, err)) return false;
    if (o.contains("noteAccent")) {
        const QJsonArray a = o["noteAccent"].toArray();
        if (a.size() != 6) { err = "token \"noteAccent\": need exactly 6 colors"; return false; }
        for (int i = 0; i < 6; ++i) {
            const QColor c(a[i].toString());
            if (!a[i].isString() || !c.isValid()) { err = "token \"noteAccent\": invalid color"; return false; }
            t.noteAccent[i] = c;
        }
    }
    for (auto [k, d] : {std::pair{"fontFamily", &t.fontFamily}, std::pair{"monoFamily", &t.monoFamily}})
        if (o.contains(k)) {
            const QString v = o[k].toString();   // D11: backslash/control chars/length would break the QSS string
            const bool bad = !o[k].isString() || v.trimmed().isEmpty() || v.size() > 200 || v.contains('"') || v.contains('\\')
                             || std::any_of(v.cbegin(), v.cend(), [](QChar c) { return c.unicode() < 0x20 || c.unicode() == 0x7f; });
            if (bad) { err = QString("token \"%1\": invalid").arg(k); return false; }
            *d = o[k].toString();
        }
    struct { const char *k; int *d; int lo, hi; } is[] = {{"baseSize", &t.baseSize, 8, 32}, {"padding", &t.padding, 0, 64},
        {"radius", &t.radius, 0, 32}, {"borderWidth", &t.borderWidth, 0, 4}};
    for (auto &e : is) if (o.contains(e.k)) {
        const int v = o[e.k].toInt(-1);
        if (!o[e.k].isDouble() || v < e.lo || v > e.hi) { err = QString("token \"%1\": must be %2..%3").arg(e.k).arg(e.lo).arg(e.hi); return false; }
        *e.d = v;
    }
    if (o.contains("lineHeight")) {
        const double v = o["lineHeight"].toDouble(-1);
        if (v < 1.0 || v > 3.0) { err = "token \"lineHeight\": must be 1.0..3.0"; return false; }
        t.lineHeight = v;
    }
    return true;
}

// QSS glyphs are cached by shape and colour outside the user's configuration.
QString glyphPath(const QString &shape, const QColor &c) {
    static const QHash<QString, QString> paths{{"tick", "M3.5 8.5l3 3 6-7"},
        {"chevron-down", "M4 6l4 4 4-4"}, {"chevron-up", "M4 10l4-4 4 4"}};
    if (!paths.contains(shape)) return {};
    static QTemporaryDir dir;
    if (!dir.isValid()) return {};
    const QString p = dir.filePath(shape + '-' + c.name().mid(1) + ".svg");
    if (!QFile::exists(p)) {
        QFile f(p);
        if (!f.open(QIODevice::WriteOnly)) return {};
        f.write(QString("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16' width='16' height='16'><path d='%1' "
                        "fill='none' stroke='%2' stroke-width='2' stroke-linecap='square'/></svg>").arg(paths[shape], c.name()).toUtf8());
    }
    return p;
}
} // namespace


double contrastRatio(const QColor &a, const QColor &b) {
    auto lum = [](const QColor &c) {
        auto ch = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
    };
    const double x = lum(a), y = lum(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

QString validateThemeObject(const QJsonObject &o, QStringList *warnings) {
    if (o["version"].toDouble(-1) != 1) return "unsupported or missing \"version\" (expected 1)";
    if (o.contains("base") && o["base"].toString() != "modernist") return "unknown base theme";
    bool any = false;
    for (bool dark : {false, true}) {
        const QString key = dark ? "dark" : "light";
        if (!o.contains(key)) continue;
        if (!o[key].isObject()) return key + ": scheme section must be an object";
        Theme t = modernist(dark);
        QString err;
        if (!applyTokens(o[key].toObject(), t, err)) return key + ": " + err;
        any = true;
        const double r = contrastRatio(t.text, t.bg);
        if (warnings && r < 4.5) warnings->append(QString("%1 scheme: text/background contrast is %2:1 (below 4.5:1, may be hard to read)").arg(key).arg(r, 0, 'f', 1));
    }
    return any ? QString() : QString("needs a \"light\" or \"dark\" section");
}

QJsonObject builtinThemeObject() {
    QJsonObject root{{"version", 1}, {"name", "modernist-copy"}, {"base", "modernist"}};
    for (bool dark : {false, true}) {
        const Theme t = modernist(dark);
        QJsonArray na;
        for (const QColor &c : t.noteAccent) na.append(c.name().toUpper());
        QJsonObject s{{"bg", t.bg.name().toUpper()}, {"surface", t.surface.name().toUpper()}, {"text", t.text.name().toUpper()},
            {"muted", t.muted.name().toUpper()}, {"accent", t.accent.name().toUpper()}, {"accentText", t.accentText.name().toUpper()},
            {"border", t.border.name().toUpper()}, {"danger", t.danger.name().toUpper()}, {"success", t.success.name().toUpper()},
            {"selection", t.selection.name().toUpper()}, {"noteAccent", na}, {"baseSize", t.baseSize}, {"lineHeight", t.lineHeight},
            {"padding", t.padding}, {"radius", t.radius}, {"borderWidth", t.borderWidth}};
        root[dark ? "dark" : "light"] = s;
    }
    return root;
}

QString lastThemeError() { return g_error; }

int popupRadius(const Theme &t) { return t.radius == 0 ? 0 : qMin(32, t.radius + 2); }

Theme loadTheme(const QString &name, bool dark) {
    g_error.clear();
    const Theme base = modernist(dark);
    if (name.isEmpty()) return base;
    QJsonObject o;
    if (isBuiltinTheme(name)) {
        const QString canonical = name.toLower();
        if (canonical == "modernist") return base;
        o = detail::presetThemeObject(canonical);
    } else {
        if (name.contains('/') || name.contains("..")) { g_error = "invalid theme name"; return base; }
        QFile f(themesDir() + '/' + name + ".json");
        if (!f.open(QIODevice::ReadOnly)) { g_error = QString("theme \"%1\" not found").arg(name); return base; }
        QJsonParseError pe;
        const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &pe);
        if (!d.isObject()) { g_error = "malformed JSON: " + pe.errorString(); return base; }
        o = d.object();
    }
    if (o["version"].toInt(-1) != 1) { g_error = "unsupported or missing \"version\" (expected 1)"; return base; }
    if (o.contains("base") && o["base"].toString() != "modernist") { g_error = "unknown base theme"; return base; }
    Theme t = base;
    QString err;
    if (o.contains(dark ? "dark" : "light")) {
        const auto v = o[dark ? "dark" : "light"];
        if (!v.isObject()) { g_error = "scheme section must be an object"; return base; }
        if (!applyTokens(v.toObject(), t, err)) { g_error = err; return base; }
    }
    return t;
}

int uiPixels(const Theme &t, int referencePx) {
    return qMax(1, qRound(referencePx * t.baseSize / 14.0));
}

QFont labelFont(const Theme &t) {
    QFont f(t.fontFamily);
    f.setPixelSize(qMax(10, t.baseSize - 3));
    f.setWeight(QFont::Bold);
    return f;
}

SurfacePalette surfaces(const Theme &t) {
    const auto c = [](const char *hex) { return QColor(QLatin1String(hex)); };
    const bool modernTokens = t.dark
        ? t.bg == c("#161618") && t.surface == c("#252527") && t.text == c("#ECECEE") && t.muted == c("#B0B0B5")
            && t.accent == c("#E89F8A") && t.border == c("#757578") && t.selection == c("#403332")
        : t.bg == c("#EAE8E1") && t.surface == c("#FFFEFB") && t.text == c("#282A25") && t.muted == c("#66695F")
            && t.accent == c("#AC4936") && t.border == c("#8C8980") && t.selection == c("#EEE4DE");
    if (modernTokens && t.dark)
        return {c("#161618"), c("#19191B"), c("#202022"), c("#252527"), c("#2C2C2F"), c("#333335"),
            c("#1F1F21"), c("#343437"), c("#403332"), c("#363638"), c("#404043"), c("#29292B"), c("#4A4A4E"), c("#3D3D40")};
    if (modernTokens)
        return {c("#EAE8E1"), c("#E6E4DC"), c("#EFEEE8"), c("#FFFEFB"), c("#F7F5EE"), c("#F0EEE5"),
            c("#FFFFFF"), c("#FFFFFF"), c("#EEE4DE"), c("#DADCD1"), c("#E8E6DC"), c("#DDD9CD"), c("#D4CFC2"), c("#E2DDD2")};

    const QColor nav = t.dark ? t.bg.darker(108) : t.bg.darker(102);
    const QColor panel = t.dark ? t.surface.lighter(108) : t.surface.lighter(102);
    const QColor control = t.dark ? t.surface.lighter(112) : t.surface.darker(103);
    const QColor overlay = t.dark ? t.surface.lighter(118) : t.surface.lighter(104);
    const QColor hover = t.dark ? t.surface.lighter(122) : t.surface.darker(105);
    const QColor pressed = t.dark ? t.surface.darker(112) : t.surface.darker(110);
    return {t.bg, nav, t.bg, t.surface, panel, control, t.surface, overlay, t.selection, t.selection,
        hover, pressed, t.border, t.dark ? t.border.darker(118) : t.border.lighter(118)};
}

QString styleSheetFor(const Theme &t) {
    const SurfacePalette srf = surfaces(t);
    const QString q = QString(R"(
QWidget { color: @text@; selection-background-color: @accent@; selection-color: @accentText@; }
QWidget[hnRole="layout"] { background: transparent; }
QDialog, QMainWindow, QStatusBar { background: @base@; }
QStatusBar { border-top: @bw@px solid @boundary@; color: @muted@; }
QStatusBar::item { border: none; }
QLabel { background: transparent; }
QLabel[hnRole="hint"] { color: @muted@; font-size: @hintSize@px; }
QLabel[hnRole="section"] { color: @muted@; font-size: @sectionSize@px; font-weight: bold; }
QLabel[hnRole="heading"] { color: @text@; font-size: @headingSize@px; font-weight: bold; }
QLabel[hnRole="danger"] { color: @danger@; font-weight: bold; }
QLabel[hnRole="accent"] { color: @accent@; }
QToolTip { background: @overlay@; color: @text@; border: @bw@px solid @boundary@; border-radius: @popupR@px; padding: 4px 8px; }
QPushButton, QToolButton { background: @control@; color: @text@; border: @bw@px solid @quietBoundary@; border-radius: @r@px;
  padding: 4px 11px; min-height: 24px; font-weight: 500; }
QToolButton { padding: 3px 7px; min-width: 16px; background: transparent; border-color: transparent; }
QPushButton:hover, QToolButton:hover { background: @hover@; color: @text@; border-color: @quietBoundary@; }
QPushButton:flat { background: transparent; border-color: transparent; }
QPushButton:flat:hover { background: @hover@; border-color: transparent; }
QPushButton:pressed, QToolButton:pressed { background: @pressed@; color: @text@; border-color: @quietBoundary@; }
QPushButton:focus, QToolButton:focus { border: 2px solid @accent@; padding: 2px 9px; }
QToolButton:focus { padding: 2px 6px; }
QPushButton:default { border-color: @accent@; }
QPushButton:disabled, QToolButton:disabled { color: @muted@; background: transparent; border-color: @quietBoundary@; }
QToolButton:checked { border-bottom: 2px solid @accent@; }
QPushButton[hnRole="primary"] { background: @accent@; color: @accentText@; border-color: @accent@; font-weight: 600; }
QPushButton[hnRole="primary"]:hover { background: @text@; color: @bg@; border-color: @text@; }
QPushButton[hnRole="primary"]:pressed { background: @accent@; color: @accentText@; }
QPushButton[hnRole="primary"]:focus { border-color: @text@; }
QPushButton[hnRole="primary"]:disabled { background: @surface@; color: @muted@; border-color: @border@; }
QLineEdit, QTextEdit, QPlainTextEdit, QAbstractSpinBox, QComboBox { background: @field@; color: @text@; border: @bw@px solid @indicator@;
  border-radius: @r@px; padding: 3px 7px; min-height: 24px; }
QTextEdit, QPlainTextEdit { padding: @pad@px; border-radius: 0; }
QLineEdit:focus, QTextEdit:focus, QPlainTextEdit:focus, QAbstractSpinBox:focus, QComboBox:focus { border: 2px solid @accent@; padding: 2px 6px; }
QTextEdit:focus, QPlainTextEdit:focus { padding: @padm@px; }
QComboBox, QAbstractSpinBox { padding-right: 31px; }
QComboBox:focus, QAbstractSpinBox:focus { padding-right: 30px; }
QComboBox { combobox-popup: 0; }
QComboBox::drop-down { subcontrol-origin: border; subcontrol-position: center right; margin-right: 1px; border: none; width: 24px; }
QComboBox::down-arrow { image: url(@down@); width: 12px; height: 12px; }
QComboBox::down-arrow:disabled { image: url(@downDisabled@); }
QAbstractSpinBox::up-button, QAbstractSpinBox::down-button { subcontrol-origin: border; width: 24px; border: none; margin: 1px; }
QAbstractSpinBox::up-button { subcontrol-position: top right; }
QAbstractSpinBox::down-button { subcontrol-position: bottom right; }
QAbstractSpinBox::up-arrow { image: url(@up@); width: 12px; height: 12px; }
QAbstractSpinBox::down-arrow { image: url(@down@); width: 12px; height: 12px; }
QAbstractSpinBox::up-arrow:disabled, QAbstractSpinBox::up-arrow:off { image: url(@upDisabled@); }
QAbstractSpinBox::down-arrow:disabled, QAbstractSpinBox::down-arrow:off { image: url(@downDisabled@); }
QComboBox QAbstractItemView { background: @overlay@; border: @bw@px solid @boundary@; selection-background-color: @selection@; selection-color: @text@; outline: 0; }
QMenu, QToolTip, QComboBox QAbstractItemView { border-radius: @popupR@px; }
QMenu { background: @overlay@; color: @text@; border: @bw@px solid @boundary@; padding: 6px; }
QMenu::item { padding: 6px 18px 6px 16px; margin: 1px 3px; border-radius: @r@px; }
QMenu::icon { left: 8px; }
QMenu::item:selected { background: @hover@; }
QMenu::item:disabled { color: @muted@; }
QMenu::separator { height: @bw@px; background: @quietBoundary@; margin: 5px 4px; }
QMenuBar { background: @base@; } QMenuBar::item:selected { background: @hover@; }
QListView, QTreeView, QTableView { background: @list@; border: @bw@px solid @boundary@; outline: 0; alternate-background-color: @list@; }
QListView::item, QTreeView::item { padding: 4px 8px; }
QListView::item:hover, QTreeView::item:hover { background: @hover@; }
QListView::item:selected, QTreeView::item:selected { background: @selected@; color: @text@; }
QHeaderView::section { background: @navigation@; color: @muted@; border: none; border-bottom: @bw@px solid @boundary@; padding: 4px 8px; font-weight: 600; }
QTabWidget::pane { border: @bw@px solid @border@; top: -1px; }
QTabBar::tab { background: transparent; color: @muted@; padding: 4px 16px; border: none; border-bottom: 2px solid transparent; font-weight: 700; }
QTabBar::tab:hover { color: @text@; }
QTabBar::tab:selected { color: @text@; border-bottom: 2px solid @accent@; }
QTabBar::tab:focus { border-bottom: 2px solid @accent@; }
QCheckBox { spacing: 8px; background: transparent; }
QCheckBox::indicator { width: 16px; height: 16px; border: @bw@px solid @text@; background: @surface@; border-radius: 0; }
QCheckBox::indicator:checked { background: @accent@; border-color: @accent@; image: url(@tick@); }
QCheckBox:focus { outline: 2px solid @accent@; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 0; border: none; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; border: none; }
QScrollBar::handle { background: @border@; border-radius: 0; min-height: 24px; min-width: 24px; }
QScrollBar::handle:hover { background: @muted@; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; background: none; border: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QSplitter::handle { background: @border@; }
)");
    QString s = q;
    const QHash<QString, QString> m{{"base", srf.base.name()}, {"bg", srf.base.name()}, {"navigation", srf.navigation.name()}, {"list", srf.list.name()},
        {"surface", srf.editor.name()}, {"border", srf.boundary.name()}, {"selection", srf.selected.name()}, {"selected", srf.selected.name()},
        {"control", srf.control.name()}, {"field", srf.field.name()}, {"overlay", srf.overlay.name()},
        {"hover", srf.hover.name()}, {"pressed", srf.pressed.name()}, {"boundary", srf.boundary.name()},
        {"quietBoundary", srf.quietBoundary.name()}, {"indicator", t.border.name()}, {"text", t.text.name()},
        {"muted", t.muted.name()}, {"accent", t.accent.name()}, {"accentText", t.accentText.name()},
        {"bw", QString::number(t.borderWidth)}, {"r", QString::number(t.radius)},
        {"popupR", QString::number(popupRadius(t))}, {"danger", t.danger.name()},
        {"hintSize", QString::number(qMax(11, t.baseSize - 1))}, {"sectionSize", QString::number(qMax(10, t.baseSize - 3))},
        {"headingSize", QString::number(t.baseSize + 6)},
        {"pad", QString::number(t.padding)}, {"padm", QString::number(qMax(0, t.padding - 1))}, {"tick", glyphPath("tick", t.accentText)},
        {"down", glyphPath("chevron-down", t.text)}, {"up", glyphPath("chevron-up", t.text)},
        {"downDisabled", glyphPath("chevron-down", t.muted)}, {"upDisabled", glyphPath("chevron-up", t.muted)}};
    // longest keys first so "accentText" is not clobbered by "accent"
    QStringList keys = m.keys();
    std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const auto &k : keys) s.replace('@' + k + '@', m[k]);
    s.replace("image: url();", "");
    return s;
}

namespace {
// D10: qApp->setStyleSheet() re-polishes every widget of every window in one blocking call (~19 ms/window). The sheet
// is instead set per top-level window: visible windows in time-boxed slices (the first slice runs synchronously),
// hidden ones when they are next shown (event filter), so the GUI thread is never blocked for long.
QString g_sheet;
QFont g_font;   // the theme font; a platform theme (qt6ct) re-applies its own app font after startup, so it is re-asserted
quint64 g_gen = 0;
constexpr int kSliceMs = 25;
const char *kGenProp = "hnSheetGen";

void applySheetTo(QWidget *w) {
    if (w->property(kGenProp).toULongLong() == g_gen) return;
    w->setProperty(kGenProp, quint64(g_gen));
    if (w->styleSheet() != g_sheet) w->setStyleSheet(g_sheet);
}

void sheetSlice(quint64 gen) {
    if (gen != g_gen) return;   // superseded by a newer theme
    QElapsedTimer t; t.start();
    for (QWidget *w : QApplication::topLevelWidgets()) {
        if (!w->isVisible()) continue;   // hidden: applied on show
        applySheetTo(w);
        if (t.elapsed() >= kSliceMs) break;
    }
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w->isVisible() && w->property(kGenProp).toULongLong() != g_gen) { QTimer::singleShot(0, qApp, [gen] { sheetSlice(gen); }); return; }
}

struct ShowFilter : QObject {
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() == QEvent::ApplicationFontChange && o == qApp && !g_font.family().isEmpty() && qApp->font() != g_font) {
            static bool busy = false;   // setFont() re-sends this event
            if (!busy) { busy = true; qApp->setFont(g_font); busy = false; }
        }
        if (e->type() == QEvent::Show && o->isWidgetType()) { auto *w = static_cast<QWidget *>(o); if (w->isWindow()) applySheetTo(w); }
        return false;
    }
};

void stageSheet(const QString &sheet) {
    static ShowFilter *filter = nullptr;
    if (!filter) { filter = new ShowFilter; filter->setParent(qApp); qApp->installEventFilter(filter); }
    if (!qApp->styleSheet().isEmpty()) qApp->setStyleSheet({});   // legacy app-wide sheet: one-time cost
    g_sheet = sheet;
    sheetSlice(++g_gen);
}
} // namespace

void applyTheme(const Theme &t) {
    if (!qApp) return;
    static bool styled = false;   // setStyle() re-polishes every widget: once is enough
    if (!styled) { styled = true; if (auto *fusion = QStyleFactory::create("Fusion")) qApp->setStyle(fusion); }
    const SurfacePalette srf = surfaces(t);
    QPalette p;
    p.setColor(QPalette::Window, srf.base); p.setColor(QPalette::WindowText, t.text);
    p.setColor(QPalette::Base, srf.field); p.setColor(QPalette::AlternateBase, srf.list);
    p.setColor(QPalette::Text, t.text); p.setColor(QPalette::Button, srf.control); p.setColor(QPalette::ButtonText, t.text);
    p.setColor(QPalette::ToolTipBase, srf.overlay); p.setColor(QPalette::ToolTipText, t.text);
    p.setColor(QPalette::Highlight, t.accent); p.setColor(QPalette::HighlightedText, t.accentText);
    p.setColor(QPalette::PlaceholderText, t.muted); p.setColor(QPalette::Link, t.accent);
    p.setColor(QPalette::Mid, srf.boundary); p.setColor(QPalette::Dark, srf.boundary);
    p.setColor(QPalette::Disabled, QPalette::Text, t.muted); p.setColor(QPalette::Disabled, QPalette::ButtonText, t.muted);
    qApp->setPalette(p);
    QFont f(t.fontFamily);
    f.setPixelSize(t.baseSize);
    g_font = f;
    qApp->setFont(f);
    QFont tab = labelFont(t);
    qApp->setFont(tab, "QTabBar");
    stageSheet(styleSheetFor(t));
}

} // namespace hn::theme
