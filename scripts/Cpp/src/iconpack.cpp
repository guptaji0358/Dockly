#include "iconpack.h"

#include <QCache>

#include <QHash>
#include <QPainter>
#include <QSvgRenderer>

namespace {

// Inner SVG markup on a 24x24 grid. The wrapper supplies stroke / fill defaults.
const QHash<QString, QString> &markup()
{
    static const QHash<QString, QString> m = {
        {"logo", R"(<path d="M12 2.8c3.6 2.1 5.7 5.7 5.7 9.9L15.2 17H8.8l-2.5-4.3C6.3 8.5 8.4 4.9 12 2.8Z"/><circle cx="12" cy="10" r="1.9"/><path d="M8.8 17 7 21l4-1.8M15.2 17 17 21l-4-1.8"/>)"},
        {"home", R"(<path d="M15 21v-8a1 1 0 0 0-1-1h-4a1 1 0 0 0-1 1v8"/><path d="M3 10a2 2 0 0 1 .709-1.528l7-5.999a2 2 0 0 1 2.582 0l7 5.999A2 2 0 0 1 21 10v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>)"},
        {"software", R"(<rect x="2" y="4" width="20" height="16" rx="2"/><path d="M10 4v4"/><path d="M2 8h20"/><path d="M6 4v4"/>)"},
        {"documents", R"(<path d="M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z"/><path d="M14 2v4a2 2 0 0 0 2 2h4"/><path d="M10 9H8"/><path d="M16 13H8"/><path d="M16 17H8"/>)"},
        {"entertainment", R"(<circle cx="12" cy="12" r="10"/><path d="M10 8l6 4-6 4Z"/>)"},
        {"browser", R"(<rect x="2" y="3" width="20" height="18" rx="2"/><path d="M2 8h20"/><path d="M5.5 5.5h.01M8.5 5.5h.01"/>)"},
        {"web", R"(<circle cx="12" cy="12" r="10"/><path d="M12 2a14.5 14.5 0 0 0 0 20 14.5 14.5 0 0 0 0-20"/><path d="M2 12h20"/>)"},
        {"collections", R"(<path d="M20 20a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-7.9a2 2 0 0 1-1.69-.9L9.6 3.9A2 2 0 0 0 7.93 3H4a2 2 0 0 0-2 2v13a2 2 0 0 0 2 2Z"/>)"},
        {"code", R"(<path d="m16 18 6-6-6-6"/><path d="m8 6-6 6 6 6"/>)"},
        {"connector", R"(<path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71"/><path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71"/>)"},
        {"sites", R"(<rect x="3" y="3" width="7" height="7" rx="1"/><rect x="14" y="3" width="7" height="7" rx="1"/><rect x="14" y="14" width="7" height="7" rx="1"/><rect x="3" y="14" width="7" height="7" rx="1"/>)"},
        {"github", R"(<path d="M15 22v-4a4.8 4.8 0 0 0-1-3.5c3 0 6-2 6-5.5.08-1.25-.27-2.48-1-3.5.28-1.15.28-2.35 0-3.5 0 0-1 0-3 1.5-2.64-.5-5.36-.5-8 0C6 2 5 2 5 2c-.3 1.15-.3 2.35 0 3.5A5.403 5.403 0 0 0 4 9c0 3.5 3 5.5 6 5.5-.39.49-.68 1.05-.85 1.65-.17.6-.22 1.23-.15 1.85v4"/><path d="M9 18c-4.51 2-5-2-7-2"/>)"},
        {"settings", R"(<path d="M21 4h-7M10 4H3M21 12h-9M8 12H3M21 20h-5M12 20H3M14 2v4M8 10v4M16 18v4"/>)"},
        {"edit", R"(<path d="M21.174 6.812a1 1 0 0 0-3.986-3.987L3.842 16.174a2 2 0 0 0-.5.83l-1.321 4.352a.5.5 0 0 0 .623.622l4.353-1.32a2 2 0 0 0 .83-.497z"/><path d="m15 5 4 4"/>)"},
        {"star", R"(<path d="M11.525 2.295a.53.53 0 0 1 .95 0l2.31 4.679a2.123 2.123 0 0 0 1.595 1.16l5.166.756a.53.53 0 0 1 .294.904l-3.736 3.638a2.123 2.123 0 0 0-.611 1.878l.882 5.14a.53.53 0 0 1-.771.56l-4.618-2.428a2.122 2.122 0 0 0-1.973 0L6.396 21.01a.53.53 0 0 1-.77-.56l.881-5.139a2.122 2.122 0 0 0-.611-1.879L2.16 9.795a.53.53 0 0 1 .294-.906l5.165-.755a2.122 2.122 0 0 0 1.597-1.16z"/>)"},
        {"star-fill", R"(<path fill="currentColor" d="M11.525 2.295a.53.53 0 0 1 .95 0l2.31 4.679a2.123 2.123 0 0 0 1.595 1.16l5.166.756a.53.53 0 0 1 .294.904l-3.736 3.638a2.123 2.123 0 0 0-.611 1.878l.882 5.14a.53.53 0 0 1-.771.56l-4.618-2.428a2.122 2.122 0 0 0-1.973 0L6.396 21.01a.53.53 0 0 1-.77-.56l.881-5.139a2.122 2.122 0 0 0-.611-1.879L2.16 9.795a.53.53 0 0 1 .294-.906l5.165-.755a2.122 2.122 0 0 0 1.597-1.16z"/>)"},
        {"close", R"(<path d="M18 6 6 18M6 6l12 12"/>)"},
        {"trash", R"(<path d="M3 6h18"/><path d="M19 6v14c0 1-1 2-2 2H7c-1 0-2-1-2-2V6"/><path d="M8 6V4c0-1 1-2 2-2h4c1 0 2 1 2 2v2"/><path d="M10 11v6M14 11v6"/>)"},
        {"grid", R"(<rect x="3" y="3" width="7" height="7" rx="1"/><rect x="14" y="3" width="7" height="7" rx="1"/><rect x="14" y="14" width="7" height="7" rx="1"/><rect x="3" y="14" width="7" height="7" rx="1"/>)"},
        {"list", R"(<path d="M3 6h.01M3 12h.01M3 18h.01M8 6h13M8 12h13M8 18h13"/>)"},
        {"compact", R"(<path d="M3 6h18M3 12h18M3 18h18"/>)"},
        {"hex", R"(<path d="M21 16V8a2 2 0 0 0-1-1.73l-7-4a2 2 0 0 0-2 0l-7 4A2 2 0 0 0 3 8v8a2 2 0 0 0 1 1.73l7 4a2 2 0 0 0 2 0l7-4A2 2 0 0 0 21 16z"/>)"},
        {"orbit", R"(<circle cx="12" cy="12" r="3"/><circle cx="19" cy="5" r="2"/><circle cx="5" cy="19" r="2"/><path d="M10.4 21.9a10 10 0 0 0 9.941-15.416"/><path d="M13.5 2.1a10 10 0 0 0-9.841 15.416"/>)"},
        {"search", R"(<circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/>)"},
        {"scan", R"(<path d="M3 7V5a2 2 0 0 1 2-2h2M17 3h2a2 2 0 0 1 2 2v2M21 17v2a2 2 0 0 1-2 2h-2M7 21H5a2 2 0 0 1-2-2v-2M7 12h10"/>)"},
        {"add", R"(<path d="M5 12h14M12 5v14"/>)"},
        {"warning", R"(<path d="m21.73 18-8-14a2 2 0 0 0-3.48 0l-8 14A2 2 0 0 0 4 21h16a2 2 0 0 0 1.73-3"/><path d="M12 9v4M12 17h.01"/>)"},
        {"check", R"(<path d="M20 6 9 17l-5-5"/>)"},
        {"open", R"(<path d="M15 3h6v6M10 14 21 3"/><path d="M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6"/>)"},
        {"locate", R"(<circle cx="12" cy="12" r="10"/><path d="M22 12h-4M6 12H2M12 6V2M12 22v-4"/>)"},
        // settings screen
        {"power", R"(<path d="M12 2v10"/><path d="M18.4 6.6a9 9 0 1 1-12.77.04"/>)"},
        {"tray", R"(<path d="M12 3v10M8 9l4 4 4-4"/><path d="M3 15v3a2 2 0 0 0 2 2h14a2 2 0 0 0 2-2v-3"/>)"},
        {"language", R"(<path d="m5 8 6 6M4 14l6-6 2-3M2 5h12M7 2h1M22 22l-5-10-5 10M14 18h6"/>)"},
        {"zap", R"(<path d="M13 2 3 14h9l-1 8 10-12h-9z"/>)"},
        {"keyboard", R"(<rect x="2" y="4" width="20" height="16" rx="2"/><path d="M6 8h.01M10 8h.01M14 8h.01M18 8h.01M8 12h.01M12 12h.01M16 12h.01M7 16h10"/>)"},
        {"dock", R"(<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M15 3v18"/>)"},
        {"panel-left", R"(<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M9 3v18"/>)"},
        {"panel-right", R"(<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M15 3v18"/>)"},
        {"panel-top", R"(<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M3 9h18"/>)"},
        {"panel-bottom", R"(<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M3 15h18"/>)"},
        {"columns", R"(<rect x="3" y="3" width="18" height="18" rx="2"/><path d="M8 3v18M16 3v18"/>)"},
        {"droplet", R"(<path d="M12 22a7 7 0 0 0 7-7c0-2-1-3.9-3-5.5S12.5 5 12 2.5C11.5 5 10 7.4 8 9.5S5 13 5 15a7 7 0 0 0 7 7z"/>)"},
        {"clock", R"(<circle cx="12" cy="12" r="10"/><path d="M12 6v6l4 2"/>)"},
        {"timer", R"(<circle cx="12" cy="14" r="8"/><path d="M10 2h4M12 14l3-3"/>)"},
        {"eye-off", R"(<path d="M9.9 4.24A9.1 9.1 0 0 1 12 4c7 0 10 8 10 8a13 13 0 0 1-1.7 2.7M6.6 6.6A13.5 13.5 0 0 0 2 12s3 8 10 8a9.7 9.7 0 0 0 5.4-1.6"/><path d="M9.9 9.9a3 3 0 1 0 4.2 4.2M2 2l20 20"/>)"},
        {"fullscreen", R"(<path d="M8 3H5a2 2 0 0 0-2 2v3M21 8V5a2 2 0 0 0-2-2h-3M3 16v3a2 2 0 0 0 2 2h3M16 21h3a2 2 0 0 0 2-2v-3"/>)"},
        {"info", R"(<circle cx="12" cy="12" r="10"/><path d="M12 16v-4M12 8h.01"/>)"},
        {"palette", R"(<path d="M12 2a10 10 0 0 0 0 20c.93 0 1.65-.75 1.65-1.69 0-.44-.18-.84-.44-1.13-.29-.29-.44-.65-.44-1.12a1.64 1.64 0 0 1 1.67-1.67h2c3.05 0 5.55-2.5 5.55-5.55C21.97 6.01 17.46 2 12 2z"/><path d="M13.5 6.5h.01M17.5 10.5h.01M8.5 7.5h.01M6.5 12.5h.01"/>)"},
        {"brush", R"(<path d="m9.06 11.9 8.07-8.06a2.85 2.85 0 1 1 4.03 4.03l-8.06 8.08"/><path d="M7.07 14.94c-1.66 0-3 1.35-3 3.02 0 1.33-2.5 1.52-2 2.02 1.08 1.1 2.49 2.02 4 2.02 2.2 0 4-1.8 4-4.04a3.01 3.01 0 0 0-3-3.02z"/>)"},
        {"sun", R"(<circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M6.34 17.66l-1.41 1.41M19.07 4.93l-1.41 1.41"/>)"},
        {"moon", R"(<path d="M12 3a6 6 0 0 0 9 9 9 9 0 1 1-9-9z"/>)"},
        {"monitor", R"(<rect x="2" y="3" width="20" height="14" rx="2"/><path d="M8 21h8M12 17v4"/>)"},
        {"pipette", R"(<path d="m2 22 1-1h3l9-9M3 21v-3l9-9"/><path d="m15 6 3.4-3.4a2.1 2.1 0 1 1 3 3L18 9l.4.4a2.1 2.1 0 1 1-3 3l-3.8-3.8a2.1 2.1 0 1 1 3-3z"/>)"},
        {"type", R"(<path d="M4 7V4h16v3M9 20h6M12 4v16"/>)"},
        {"smile", R"(<circle cx="12" cy="12" r="10"/><path d="M8 14s1.5 2 4 2 4-2 4-2M9 9h.01M15 9h.01"/>)"},
        {"reset", R"(<path d="M3 12a9 9 0 1 0 9-9 9.75 9.75 0 0 0-6.74 2.74L3 8"/><path d="M3 3v5h5"/>)"},
        {"refresh", R"(<path d="M3 12a9 9 0 0 1 15-6.7L21 8"/><path d="M21 3v5h-5"/><path d="M21 12a9 9 0 0 1-15 6.7L3 16"/><path d="M3 21v-5h5"/>)"},
        {"history", R"(<path d="M3 12a9 9 0 1 0 9-9 9.75 9.75 0 0 0-6.74 2.74L3 8"/><path d="M3 3v5h5M12 7v5l4 2"/>)"},
        {"hash", R"(<path d="M4 9h16M4 15h16M10 3 8 21M16 3l-2 18"/>)"},
        {"running", R"(<circle cx="12" cy="12" r="10"/><circle cx="12" cy="12" r="3" fill="currentColor"/>)"},
        {"window-front", R"(<rect x="8" y="8" width="13" height="13" rx="2"/><path d="M16 8V5a2 2 0 0 0-2-2H5a2 2 0 0 0-2 2v9a2 2 0 0 0 2 2h3"/>)"},
        {"shield", R"(<path d="M20 13c0 5-3.5 7.5-7.66 8.95a1 1 0 0 1-.67-.01C7.5 20.5 4 18 4 13V6a1 1 0 0 1 1-1c2 0 4.5-1.2 6.24-2.72a1.17 1.17 0 0 1 1.52 0C14.51 3.81 17 5 19 5a1 1 0 0 1 1 1z"/>)"},
        {"shield-check", R"(<path d="M20 13c0 5-3.5 7.5-7.66 8.95a1 1 0 0 1-.67-.01C7.5 20.5 4 18 4 13V6a1 1 0 0 1 1-1c2 0 4.5-1.2 6.24-2.72a1.17 1.17 0 0 1 1.52 0C14.51 3.81 17 5 19 5a1 1 0 0 1 1 1z"/><path d="m9 12 2 2 4-4"/>)"},
        {"gamepad", R"(<rect x="2" y="6" width="20" height="12" rx="4"/><path d="M6 12h4M8 10v4M15 13h.01M18 11h.01"/>)"},
        {"confirm", R"(<circle cx="12" cy="12" r="10"/><path d="M9.09 9a3 3 0 0 1 5.83 1c0 2-3 3-3 3M12 17h.01"/>)"},
        {"rocket", R"(<path d="M4.5 16.5c-1.5 1.26-2 5-2 5s3.74-.5 5-2c.71-.84.7-2.13-.09-2.91a2.18 2.18 0 0 0-2.91-.09z"/><path d="m12 15-3-3a22 22 0 0 1 2-3.95A12.88 12.88 0 0 1 22 2c0 2.72-.78 7.5-6 11a22 22 0 0 1-4 2z"/><path d="M9 12H4s.55-3.03 2-4c1.62-1.08 5 0 5 0M12 15v5s3.03-.55 4-2c1.08-1.62 0-5 0-5"/>)"},
        {"ban", R"(<circle cx="12" cy="12" r="10"/><path d="m4.9 4.9 14.2 14.2"/>)"},
        {"feather", R"(<path d="M12.67 19a2 2 0 0 0 1.416-.588l6.154-6.172a6 6 0 0 0-8.49-8.49L5.586 9.914A2 2 0 0 0 5 11.328V18a1 1 0 0 0 1 1z"/><path d="M16 8 2 22M17.5 15H9"/>)"},
        {"activity", R"(<path d="M22 12h-4l-3 9L9 3l-3 9H2"/>)"},
        {"gauge", R"(<path d="m12 14 4-4"/><path d="M3.34 19a10 10 0 1 1 17.32 0"/>)"},
        {"cpu", R"(<rect x="5" y="5" width="14" height="14" rx="2"/><rect x="9" y="9" width="6" height="6"/><path d="M9 2v3M15 2v3M9 19v3M15 19v3M2 9h3M2 15h3M19 9h3M19 15h3"/>)"},
        {"gpu", R"(<path d="M2 21V3M2 5h18a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H2M6 17v3M10 17v3"/><circle cx="16" cy="11" r="2.5"/><circle cx="8" cy="11" r="2.5"/>)"},
        {"ram", R"(<path d="M3 7h18a1 1 0 0 1 1 1v8H2V8a1 1 0 0 1 1-1zM6 10v3M10 10v3M14 10v3M18 10v3M5 16v3M9 16v3M15 16v3M19 16v3"/>)"},
        {"sparkles", R"(<path d="M11 4 13 10l6 2-6 2-2 6-2-6-6-2 6-2z"/><path d="M20 3v4M22 5h-4"/>)"},
        {"layers", R"(<path d="m12 2 10 5-10 5L2 7z"/><path d="m2 17 10 5 10-5M2 12l10 5 10-5"/>)"},
        {"play", R"(<path d="m6 3 14 9-14 9z"/>)"},
        {"volume", R"(<path d="M11 5 6 9H2v6h4l5 4z"/><path d="M15.5 8.5a5 5 0 0 1 0 7M19 5a10 10 0 0 1 0 14"/>)"},
        {"pause", R"(<rect x="6" y="4" width="4" height="16" rx="1"/><rect x="14" y="4" width="4" height="16" rx="1"/>)"},
        {"float", R"(<path d="m12 3 6 3.5v6L12 16l-6-3.5v-6z"/><path d="M7 21h10"/>)"},
        {"level-low", R"(<path d="M5 20v-4"/>)"},
        {"level-mid", R"(<path d="M5 20v-4M12 20V10"/>)"},
        {"level-high", R"(<path d="M5 20v-4M12 20V10M19 20V4"/>)"},
        {"database", R"(<ellipse cx="12" cy="5" rx="9" ry="3"/><path d="M3 5v14c0 1.66 4 3 9 3s9-1.34 9-3V5M3 12c0 1.66 4 3 9 3s9-1.34 9-3"/>)"},
        {"download", R"(<path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4M7 10l5 5 5-5M12 15V3"/>)"},
        {"upload", R"(<path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4M17 8l-5-5-5 5M12 3v12"/>)"},
        {"folder-open", R"(<path d="m6 14 1.5-2.9A2 2 0 0 1 9.24 10H20a2 2 0 0 1 1.94 2.5l-1.54 6a2 2 0 0 1-1.95 1.5H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h3.9a2 2 0 0 1 1.69.9l.81 1.2a2 2 0 0 0 1.67.9H18a2 2 0 0 1 2 2v2"/>)"},
        {"eraser", R"(<path d="m7 21-4.3-4.3a2.4 2.4 0 0 1 0-3.4l9.6-9.6a2.4 2.4 0 0 1 3.4 0l5.6 5.6a2.4 2.4 0 0 1 0 3.4L13 21M22 21H7M5 11l9 9"/>)"},
        {"wrench", R"(<path d="M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.77-3.77a6 6 0 0 1-7.94 7.94l-6.91 6.91a2.12 2.12 0 0 1-3-3l6.91-6.91a6 6 0 0 1 7.94-7.94l-3.76 3.76z"/>)"},
    };
    return m;
}

QByteArray svgFor(const QString &name, const QColor &color)
{
    const QString inner = markup().value(name);
    if (inner.isEmpty())
        return {};
    // keep the alpha (QColor::name() drops it) and inset the 24-grid slightly so round caps never clip at the edge
    const QString alpha = QString::number(color.alphaF(), 'f', 3);
    return QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='-0.5 -0.5 25 25' fill='none' "
                          "stroke='%1' stroke-opacity='%3' fill-opacity='%3' stroke-width='2' "
                          "stroke-linecap='round' stroke-linejoin='round' color='%1'>%2</svg>")
        .arg(color.name(), inner, alpha)
        .replace(QLatin1String("currentColor"), color.name())
        .toUtf8();
}

} // namespace

namespace IconPack {

QStringList names() { return markup().keys(); }

QPixmap pixmap(const QString &name, int px, const QColor &color)
{
    if (px <= 0)
        return {};
    static QCache<QString, QPixmap> cache(1024); // KB; icons are cheap to re-rasterise
    const QString key = name + QLatin1Char('|') + QString::number(px) + QLatin1Char('|') + color.name(QColor::HexArgb);
    if (const QPixmap *hit = cache.object(key))
        return *hit;

    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    const QByteArray svg = svgFor(name, color);
    if (!svg.isEmpty()) {
        QSvgRenderer r(svg);
        QPainter p(&pm);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        r.render(&p, QRectF(0, 0, px, px));
    }
    cache.insert(key, new QPixmap(pm), qMax(1, px * px * 4 / 1024));
    return pm;
}

} // namespace IconPack
