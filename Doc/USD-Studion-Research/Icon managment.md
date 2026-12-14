Für dieses Setup empfehle ich dir eine Kombination aus **Lucide (ISC) + Tabler Icons (MIT)** als Basis, automatisiert über ein **kleines Python-Build-Skript**, das alle Icons (inklusive KI-generierter) normalisiert und nur die tatsächlich genutzten Dateien als Qt-Ressource einbindet.

So hältst du Lizenz-Compliance, visuellen Stil (24×24 Grid, 2px Strichstärke) und Theme-Support sauber zusammen.

---

1. Der Gesamt-Workflow im Überblick

![ASCII diagram](data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAmwAAAEmCAYAAADfvsyyAAAgAElEQVR4Xu3dfZAlV3nf8dN3Vm8gUlK0S8LLaAZJicF2Cv4CbErr5VWkiqJkNLPgyCEbYxAKJBRIu7IglseKAYkVDtguAxtTVoGEhGYW1gVORSAkITlGIvgFKzaOLanmslhKMAhEBMFo53bqaZ3n8Mwzp+/b3pk5M/v9VKlm7um+3adPnz7nd7vvaqoAAACAolVF1w4AAAAENgAAgNJxhw0AAKBwBDYAAIDCEdgAAAAKR2ADAAAoHIENAACgcAQ2AACAwhHYAAAACkdgAwAAKByBDQAAoHAENgAAgMIR2AAAAApHYAMAACgcgQ0AAKBwBDYAAIDCEdgAAAAKR2ADAAAoHIENAACgcAQ2AACAwhHYAAAACkdgAwAAKByBDQAAoHAENgAAgMIR2AAAAApHYAMAACgcgQ0AAKBwBDYAAIDCEdgAAAAKR2ADAAAoHIENAACgcAQ2AACAwhHYAAAACkdgAwAAKNzYge2yAwfmqqr3y51q6rmhCk9OC4BNUodQh159fx3q23dUU++55pprvrMRVTlw4MAz61C/K3SqF1VVNbsR+8T2J/25rntfrevw2fdfe/B92/+IAfQzVmB7xxXveG6nmrrr9CedftpznvPsk5785NNDVY21KWBijh07Fh588IGVhx5+uNer6/d//cHl/7i4uLiSVlgHdV1X+3/lils6nerCs6fP7szOzHSqTictB8b1ox/9KHztr7+28t3vfPdYr1dfet373vf7aSGAE85YKeuyK/b/+lSn865f2X/F1OmnE9ZQhrquw8rKSvjEzTfVf/O3f9M97eRT/9nCwsKx9azdwsLCqY/9v+9/70U/+6Kpf3nBKzudTocPL5gI6c/HVo6FD/zWB3vf+96jt1/z7mtenhYCOOGMF9gO7L/hWbOzr730kjfvkAkKKMm9X743HP70p1YefeS7px06dOjx9azbZVde9uyq1/mrS954SXXeueemcmASJLT94X/9w/DH9/zxN977G++dTgsAnHDGCmyXX7H/lp98znPm971+H3cTUJyv/sVXww2fuLH3D6f98MzfXvjt761nBd9xxRXP7YTen73t3/+H6pnPeGYqByZBAtsXbv9CuO0Lt33z2vde+0/SAgAnnDED2+WLz3n2T879239TbmDrdrvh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)

---

2. Icon-Quellen & KI-Generator (MIT/ISC-konform)

3. **Basis-Set (MIT/ISC):** Nutze **Lucide** für Standard-UI & Transform-Gizmos (`move-3d`, `rotate-3d`, `scale-3d`, `axis-3d`, `box`, `layers`, `eye`, `lock`) und **Tabler Icons** für zusätzliche 3D-Primitives & Shader-Icons (`sphere`, `cone`, `cylinder`, `pyramid`, `3d-cube-sphere`, `texture`, `sun`, `camera`, `bone`). Beide nutzen ein **24×24 Grid mit `stroke-width="2"`**.
4. **Spezial-Icons per KI (z. B. _Mesh Subdivision_, _UV Unwrap_, _Rigging Weight_, _NavMesh_):**  
    Erzeuge diese mit einem LLM (Claude / GPT) anhand des Lucide-Prompts und speichere sie im selben Ordner ab.

---

3. Automatisierung: Nur genutzte Icons einbinden & vereinheitlichen

Statt tausende Icons ins Repository zu legen, pflegst du eine einfache Liste (`used_icons.txt`) oder lässt ein Skript deinen C++-Code nach Icon-Namen scannen.

**`sync_icons.py` (läuft vor dem CMake-Build):**

- Kopiert **nur** die in `used_icons.txt` gelisteten SVGs ins Build-Verzeichnis.
- Erzwingt einheitliche Attribute (`stroke="currentColor"`, `stroke-width="2"`), damit auch zugekaufte Tabler- oder KI-SVGs identisch aussehen.

python

```
import os, re, shutil

RAW_DIR = "assets/icons_raw"
OUT_DIR = "generated/icons"
USED_LIST = "assets/used_icons.txt"

os.makedirs(OUT_DIR, exist_ok=True)

with open(USED_LIST, "r") as f:
    icons = [line.strip() for line in f if line.strip() and not line.startswith("#")]

for name in icons:
    src = os.path.join(RAW_DIR, f"{name}.svg")
    if not os.path.exists(src):
        print(f"WARNUNG: Icon '{name}.svg' fehlt!")
        continue

    with open(src, "r", encoding="utf-8") as svg_file:
        content = svg_file.read()

    # Vereinheitlichung auf Lucide-Standard für Qt-Recoloring
    content = re.sub(r'stroke="[^"]+"', 'stroke="currentColor"', content)
    content = re.sub(r'stroke-width="[^"]+"', 'stroke-width="2"', content)

    with open(os.path.join(OUT_DIR, f"{name}.svg"), "w", encoding="utf-8") as out_file:
        out_file.write(content)
```

Verwende Code mit Vorsicht.

In **`CMakeLists.txt`** bindest du danach nur die generierten Dateien ein:

cmake

```
file(GLOB GENERATED_ICONS "${CMAKE_CURRENT_BINARY_DIR}/generated/icons/*.svg")

qt_add_resources(MyEngineApp "app_icons"
    PREFIX "/icons"
    BASE "${CMAKE_CURRENT_BINARY_DIR}/generated/icons"
    FILES ${GENERATED_ICONS}
)
```

Verwende Code mit Vorsicht.

---

4. Dark & Bright Mode in Qt 6 (C++) ohne Manual-Updates

Damit sich beim Umschalten zwischen Dark- und Light-Mode **alle Icons in Toolbars, Buttons und Tree-Views automatisch umfärben**, nutzt du eine eigene **`QIconEngine`-Klasse** statt statischer `QPixmap`-Objekte. Qt ruft `paint()` bei jedem Theme-Wechsel neu auf.

cpp

```
#pragma once
#include <QIconEngine>
#include <QSvgRenderer>
#include <QPainter>
#include <QFile>
#include <QApplication>
#include <QPalette>

class ThemeSvgIconEngine : public QIconEngine {
public:
    explicit ThemeSvgIconEngine(const QString& svgPath) : m_path(svgPath) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        QFile file(m_path);
        if (!file.open(QIODevice::ReadOnly)) return;

        // Farbe dynamisch aus der aktuellen Qt-Palette (Dark/Light) holen
        QPalette pal = QApplication::palette();
        QColor color = (mode == QIcon::Disabled)
            ? pal.color(QPalette::Disabled, QPalette::ButtonText)
            : pal.color(QPalette::Active, QPalette::ButtonText);

        QByteArray svgData = file.readAll();
        svgData.replace("currentColor", color.name(QColor::HexRgb).toUtf8());

        QSvgRenderer renderer(svgData);
        renderer.render(painter, rect);
    }

    QIconEngine* clone() const override {
        return new ThemeSvgIconEngine(m_path);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }

private:
    QString m_path;
};

// Einfache Factory-Funktion für deinen Code:
inline QIcon themeIcon(const QString& name) {
    return QIcon(new ThemeSvgIconEngine(":/icons/" + name + ".svg"));
}
```

Verwende Code mit Vorsicht.

Anwendung in deiner Engine-UI:

cpp

```
// Einmal zuweisen – passt sich bei QApplication::setPalette(...) automatisch an:
translateAction->setIcon(themeIcon("move-3d"));
subdivideBtn->setIcon(themeIcon("ai-mesh-subdivide"));
```

Verwende Code mit Vorsicht.

_(Tipp: Für hohe Performance bei vielen Icons im Outliner/Szenengraph kannst du in `ThemeSvgIconEngine` noch einen kleinen `QPixmapCache` nach `path + color + size` ergänzen, damit das SVG nicht bei jedem Repaint neu geparst wird.)_

Möchtest du, dass ich dir:

- Den **AI-System-Prompt inkl. Referenz-SVGs für typische 3D-Engine-Icons** (z. B. _Mesh, Material/Shader, Rig/Bone, Collider, Prefab_) zusammenstelle?
- Oder direkt die **C++-Caching-Erweiterung** für `ThemeSvgIconEngine` (wichtig für große Szenen-Hierarchien) schreibe?

Hier ist die vollständige ThemeSvgIconEngine **mit zweistufigem Caching** (`QPixmapCache` für gerenderte Pixel + statischer `QHash` für rohe SVG-Dateidaten) und sauberem HiDPI/Retina-Support.

Damit werden SVGs weder bei jedem Repaint neu von der Ressource geladen noch neu gerendert – selbst wenn im Szenengraph (Outliner) tausende Nodes gleichzeitig gezeichnet werden.

`ThemeSvgIconEngine.h` (Qt 6 C++17/20)

cpp

```
#pragma once

#include <QApplication>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QPixmapCache>
#include <QSvgRenderer>

class ThemeSvgIconEngine : public QIconEngine {
public:
    explicit ThemeSvgIconEngine(const QString& svgPath) : m_path(svgPath) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        if (rect.isEmpty()) return;

        // DevicePixelRatio für scharfe Darstellung auf 4K / Retina-Displays ermitteln
        qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : qApp->devicePixelRatio();
        QSize physicalSize = QSize(qRound(rect.width() * dpr), qRound(rect.height() * dpr));

        QPixmap pm = getCachedPixmap(physicalSize, dpr, mode, state);
        if (!pm.isNull()) {
            painter->drawPixmap(rect, pm);
        }
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        if (size.isEmpty()) return QPixmap();

        qreal dpr = qApp->devicePixelRatio();
        QSize physicalSize = QSize(qRound(size.width() * dpr), qRound(size.height() * dpr));
        return getCachedPixmap(physicalSize, dpr, mode, state);
    }

    QIconEngine* clone() const override {
        return new ThemeSvgIconEngine(m_path);
    }

private:
    QString m_path;

    // Stufe 1: Rohe SVG-Daten im RAM halten (vermeidet wiederholtes QFile::open)
    static QByteArray loadRawSvg(const QString& path) {
        static QHash<QString, QByteArray> s_rawSvgCache;
        auto it = s_rawSvgCache.constFind(path);
        if (it != s_rawSvgCache.constEnd()) {
            return it.value();
        }

        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return QByteArray();
        }

        QByteArray data = file.readAll();
        s_rawSvgCache.insert(path, data);
        return data;
    }

    // Aktuelle Farbe basierend auf Palette (Dark/Light Mode) und Icon-Status bestimmen
    static QColor resolveColor(QIcon::Mode mode, QIcon::State state) {
        QPalette pal = QApplication::palette();

        if (mode == QIcon::Disabled) {
            return pal.color(QPalette::Disabled, QPalette::ButtonText);
        }
        if (mode == QIcon::Selected || state == QIcon::On) {
            // Optional: Highlight-Farbe für aktive Tool-Buttons in der Engine
            return pal.color(QPalette::Active, QPalette::Highlight);
        }
        return pal.color(QPalette::Active, QPalette::ButtonText);
    }

    // Stufe 2: Fertig gerenderte QPixmaps über Qt's globalen QPixmapCache cachen
    QPixmap getCachedPixmap(const QSize& physicalSize, qreal dpr, QIcon::Mode mode, QIcon::State state) const {
        QColor color = resolveColor(mode, state);

        // Eindeutiger Cache-Key aus Pfad, physischer Größe und Hex-Farbe (inkl. Alpha)
        QString cacheKey = QStringLiteral("theme_svg:%1:%2x%3:%4")
                               .arg(m_path)
                               .arg(physicalSize.width())
                               .arg(physicalSize.height())
                               .arg(color.name(QColor::HexArgb));

        QPixmap pm;
        if (QPixmapCache::find(cacheKey, &pm)) {
            return pm;
        }

        QByteArray svgData = loadRawSvg(m_path);
        if (svgData.isEmpty()) {
            return QPixmap();
        }

        svgData.replace("currentColor", color.name(QColor::HexRgb).toUtf8());

        QSvgRenderer renderer(svgData);
        if (!renderer.isValid()) {
            return QPixmap();
        }

        pm = QPixmap(physicalSize);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(dpr);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        renderer.render(&p, QRectF(0, 0, physicalSize.width() / dpr, physicalSize.height() / dpr));
        p.end();

        QPixmapCache::insert(cacheKey, pm);
        return pm;
    }
};

// Factory-Funktion für deinen Engine-Code
inline QIcon themeIcon(const QString& name) {
    return QIcon(new ThemeSvgIconEngine(QStringLiteral(":/icons/%1.svg").arg(name)));
}
```

Verwende Code mit Vorsicht.

Drei wichtige Praxis-Tipps für deine Engine

1. **Cache-Größe in `main.cpp` erhöhen:**  
    Standardmäßig reserviert `QPixmapCache` in Qt nur 10 MB. Für eine grafiklastige 3D-Engine mit vielen Viewports und Icons solltest du das Limit beim Start etwas anheben:
    
    cpp
    
    ```
    QPixmapCache::setCacheLimit(32768); // 32 MB in Kilobyte
    ```
    
    Verwende Code mit Vorsicht.
    
2. **Automatisches Theme-Update:**  
    Da die aktuelle Hex-Farbe (`color.name(...)`) Teil des `cacheKey` ist, musst du beim Umschalten zwischen Dark- und Light-Mode via `qApp->setPalette(...)` den Cache **nicht** manuell leeren – Qt generiert automatisch die neuen Farbvarianten und verwirft alte Einträge per LRU (Least Recently Used).
3. **Active/Checked-Zustand für Toolbar-Tools:**  
    In `resolveColor` wird `state == QIcon::On` (z. B. aktiviertes Move- oder Rotate-Gizmo in der Toolbar) automatisch mit `QPalette::Highlight` eingefärbt. Falls du dort lieber die normale Textfarbe möchtest, entferne einfach `|| state == QIcon::On`.

Soll ich dir als Nächstes noch den **AI-System-Prompt inkl. 3D-Engine-Referenz-SVGs** (für eigene Icons wie _Mesh, Shader, Collider, Bone_) zusammenstellen oder ein **CMake-Custom-Target**, das das Python-Icon-Skript vor jedem Build automatisch ausführt?