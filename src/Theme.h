#pragma once

#include <QColor>
#include <QFont>
#include <QString>

// 全局视觉规范：暗色玻璃 + 樱粉/冰蓝点缀
namespace Theme {

inline const QColor Bg(16, 17, 22, 232);
inline const QColor Panel(26, 27, 34, 242);
inline const QColor PanelSoft(38, 40, 50, 200);
inline const QColor Stroke(255, 255, 255, 22);
inline const QColor Accent(232, 158, 176);      // 樱粉
inline const QColor AccentDim(232, 158, 176, 90);
inline const QColor Accent2(142, 190, 226);     // 冰蓝
inline const QColor Text(235, 236, 242);
inline const QColor TextDim(148, 152, 164);
inline const QColor Good(126, 205, 160);
inline const QColor Warn(232, 190, 120);
inline const QColor Bad(226, 118, 118);

inline QString uiFamily()
{
    return QStringLiteral("Microsoft YaHei UI");
}

inline QFont uiFont(int px, bool bold = false)
{
    QFont f(uiFamily());
    f.setPixelSize(px);
    f.setBold(bold);
    f.setHintingPreference(QFont::PreferNoHinting);
    return f;
}

inline QString dialogStyle()
{
    return QStringLiteral(
        "QDialog, QWidget#dlgRoot { background: #16171c; color: #ebeef2; }"
        "QTabWidget::pane { border: 1px solid rgba(255,255,255,18); border-radius: 10px; top: -1px; }"
        "QTabBar::tab { background: transparent; color: #9498a4; padding: 8px 18px; margin-right: 4px;"
        "  border: none; border-bottom: 2px solid transparent; }"
        "QTabBar::tab:selected { color: #e89eb0; border-bottom: 2px solid #e89eb0; }"
        "QTabBar::tab:hover { color: #d8dae2; }"
        "QLabel { color: #c9ccd6; }"
        "QLabel#hint { color: #7f8494; }"
        "QLineEdit, QPlainTextEdit, QSpinBox, QDoubleSpinBox, QComboBox {"
        "  background: #1e2029; border: 1px solid rgba(255,255,255,20); border-radius: 7px;"
        "  padding: 5px 8px; color: #ebeef2; selection-background-color: #e89eb0; }"
        "QLineEdit:focus, QPlainTextEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus {"
        "  border: 1px solid #e89eb0; }"
        "QComboBox QAbstractItemView { background: #1e2029; color: #ebeef2; border: 1px solid #35384a;"
        "  selection-background-color: #e89eb0; selection-color: #16171c; }"
        "QCheckBox { color: #c9ccd6; spacing: 8px; }"
        "QCheckBox::indicator { width: 16px; height: 16px; border-radius: 4px;"
        "  border: 1px solid rgba(255,255,255,50); background: #1e2029; }"
        "QCheckBox::indicator:checked { background: #e89eb0; border: 1px solid #e89eb0; }"
        "QPushButton { background: #262833; border: 1px solid rgba(255,255,255,22); border-radius: 8px;"
        "  padding: 7px 16px; color: #e6e8ee; }"
        "QPushButton:hover { background: #2f3240; border-color: rgba(232,158,176,120); }"
        "QPushButton#primary { background: #e89eb0; color: #1a1216; border: none; font-weight: bold; }"
        "QPushButton#primary:hover { background: #f0adbd; }"
        "QGroupBox { border: 1px solid rgba(255,255,255,18); border-radius: 10px; margin-top: 14px;"
        "  padding-top: 10px; color: #b9bdc9; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 6px; color: #e89eb0; }"
        "QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }"
        "QScrollBar::handle:vertical { background: rgba(255,255,255,40); border-radius: 4px; min-height: 24px; }"
        "QScrollBar::add-line, QScrollBar::sub-line { height: 0; }"
        "QToolTip { background: #1e2029; color: #ebeef2; border: 1px solid #35384a; padding: 4px; }");
}

inline QString menuStyle()
{
    return QStringLiteral(
        "QMenu { background: #1a1b22; color: #e6e8ee; border: 1px solid rgba(255,255,255,30);"
        "  border-radius: 10px; padding: 6px; }"
        "QMenu::item { padding: 7px 22px 7px 14px; border-radius: 6px; }"
        "QMenu::item:selected { background: rgba(232,158,176,60); color: #ffffff; }"
        "QMenu::separator { height: 1px; background: rgba(255,255,255,20); margin: 5px 8px; }");
}

} // namespace Theme
