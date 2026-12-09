#pragma once

#include "eui_neo.h"

namespace app::ui {

inline eui::Color Rgb(unsigned int value, float alpha = 1.0f) {
    return {
        static_cast<float>((value >> 16u) & 0xffu) / 255.0f,
        static_cast<float>((value >> 8u) & 0xffu) / 255.0f,
        static_cast<float>(value & 0xffu) / 255.0f,
        alpha,
    };
}

struct Metrics {
    float space4 = 4.0f;
    float space8 = 8.0f;
    float space12 = 12.0f;
    float space16 = 16.0f;
    float space24 = 24.0f;

    float sidebarWidth = 220.0f;
    float sidebarWidthCompact = 208.0f;
    float sidebarIconWidth = 64.0f;
    float pagePadding = 24.0f;
    float pagePaddingCompact = 16.0f;
    float pageHeaderHeight = 72.0f;
    float pageHeaderTop = 16.0f;
    float toolbarHeight = 36.0f;
    float controlHeight = 32.0f;
    float fieldHeight = 36.0f;
    float tableHeaderHeight = 36.0f;
    float tableRowHeight = 40.0f;
    float statusBarHeight = 28.0f;
    float detailPanelWidth = 320.0f;
    float detailPanelBottomHeight = 212.0f;
    float navItemHeight = 36.0f;
    float navItemGap = 4.0f;
    float emptyStateIconSize = 28.0f;
    float dialogWidth = 520.0f;
    float dialogHeight = 330.0f;

    float radiusControl = 6.0f;
    float radiusPanel = 8.0f;
    float hairline = 1.0f;

    float fontCaption = 12.0f;
    float fontBody = 13.0f;
    float fontControl = 14.0f;
    float fontSection = 16.0f;
    float fontPageTitle = 20.0f;
    float fontMetric = 24.0f;

    float lineCaption = 17.0f;
    float lineBody = 19.0f;
    float lineControl = 20.0f;
    float lineTitle = 26.0f;
};

struct Palette {
    eui::Color background;
    eui::Color surface;
    eui::Color surfaceSecondary;
    eui::Color hover;
    eui::Color selected;
    eui::Color border;
    eui::Color text;
    eui::Color textMuted;
    eui::Color textDisabled;
    eui::Color accent;
    eui::Color focus;
    eui::Color success;
    eui::Color warning;
    eui::Color danger;
    eui::Color info;
    eui::Color successSurface;
    eui::Color warningSurface;
    eui::Color dangerSurface;
    eui::Color infoSurface;
    eui::Color shadow;
    eui::Color dialogShadow;
};

struct Tokens {
    Palette color;
    Metrics metrics;
    components::theme::ThemeColorTokens component;
    eui::Shadow panelShadow;
    eui::Shadow dialogShadow;
    bool dark = false;
};

inline Tokens MakeTokens(bool dark) {
    Tokens tokens;
    tokens.dark = dark;
    if (dark) {
        tokens.color = {
            Rgb(0x0F172A),
            Rgb(0x172033),
            Rgb(0x1E293B),
            Rgb(0x26344A),
            Rgb(0x1E3A5F),
            Rgb(0x334155),
            Rgb(0xF1F5F9),
            Rgb(0xA8B4C8),
            Rgb(0x64748B),
            Rgb(0x60A5FA),
            Rgb(0x93C5FD),
            Rgb(0x4ADE80),
            Rgb(0xFBBF24),
            Rgb(0xF87171),
            Rgb(0x60A5FA),
            Rgb(0x123524),
            Rgb(0x3A2B12),
            Rgb(0x3A1D22),
            Rgb(0x172C4A),
            Rgb(0x000000, 0.30f),
            Rgb(0x000000, 0.46f),
        };
    } else {
        tokens.color = {
            Rgb(0xF3F6FA),
            Rgb(0xFFFFFF),
            Rgb(0xF6F8FC),
            Rgb(0xEDF2F9),
            Rgb(0xE7F0FF),
            Rgb(0xD9E2EF),
            Rgb(0x172033),
            Rgb(0x526078),
            Rgb(0x8B97AA),
            Rgb(0x2563EB),
            Rgb(0x2563EB),
            Rgb(0x18794E),
            Rgb(0x9A6700),
            Rgb(0xC9372C),
            Rgb(0x1D4ED8),
            Rgb(0xECFDF5),
            Rgb(0xFFF8E5),
            Rgb(0xFEF3F2),
            Rgb(0xEFF6FF),
            Rgb(0x1A2433, 0.06f),
            Rgb(0x1A2433, 0.14f),
        };
    }

    auto& component = tokens.component;
    component.background = tokens.color.background;
    component.primary = tokens.color.accent;
    component.surface = tokens.color.surface;
    component.surfaceHover = tokens.color.hover;
    component.surfaceActive = tokens.color.selected;
    component.text = tokens.color.text;
    component.border = tokens.color.border;
    component.dark = dark;

    auto& metrics = component.metrics;
    metrics.typography.micro = tokens.metrics.fontCaption;
    metrics.typography.caption = tokens.metrics.fontCaption;
    metrics.typography.hint = tokens.metrics.fontBody;
    metrics.typography.label = tokens.metrics.fontBody;
    metrics.typography.option = tokens.metrics.fontControl;
    metrics.typography.body = tokens.metrics.fontControl;
    metrics.typography.input = tokens.metrics.fontControl;
    metrics.typography.control = tokens.metrics.fontControl;
    metrics.typography.cardTitle = tokens.metrics.fontSection;
    metrics.typography.subtitle = tokens.metrics.fontSection;
    metrics.typography.title = tokens.metrics.fontPageTitle;
    metrics.typography.heading = tokens.metrics.fontPageTitle;
    metrics.typography.headline = tokens.metrics.fontMetric;
    metrics.typography.displayCompact = tokens.metrics.fontMetric;
    metrics.typography.display = tokens.metrics.fontMetric;
    metrics.typography.hero = tokens.metrics.fontMetric;

    metrics.typography.lineGapTight = 2.0f;
    metrics.typography.lineGap = 3.0f;
    metrics.typography.lineGapRelaxed = 4.0f;
    metrics.typography.lineGapLoose = 5.0f;
    metrics.typography.lineGapComfortable = 6.0f;
    metrics.typography.lineGapWide = 7.0f;

    metrics.spacing.hairline = tokens.metrics.hairline;
    metrics.spacing.micro = 2.0f;
    metrics.spacing.tiny = tokens.metrics.space4;
    metrics.spacing.small = 6.0f;
    metrics.spacing.compact = tokens.metrics.space8;
    metrics.spacing.control = 10.0f;
    metrics.spacing.content = tokens.metrics.space12;
    metrics.spacing.section = tokens.metrics.space16;
    metrics.spacing.large = 20.0f;
    metrics.spacing.panel = tokens.metrics.space24;
    metrics.spacing.header = 30.0f;
    metrics.spacing.page = 40.0f;
    metrics.spacing.overlay = 48.0f;

    metrics.radius.micro = 2.0f;
    metrics.radius.tiny = 4.0f;
    metrics.radius.small = 4.0f;
    metrics.radius.control = 5.0f;
    metrics.radius.tooltip = tokens.metrics.radiusControl;
    metrics.radius.popup = tokens.metrics.radiusControl;
    metrics.radius.card = tokens.metrics.radiusPanel;
    metrics.radius.elevated = tokens.metrics.radiusPanel;
    metrics.radius.overlay = tokens.metrics.radiusControl;
    metrics.radius.section = tokens.metrics.radiusPanel;
    metrics.radius.feature = tokens.metrics.radiusPanel;
    metrics.radius.full = 999.0f;

    metrics.control.progress = 8.0f;
    metrics.control.indicator = 18.0f;
    metrics.control.switchHeight = 22.0f;
    metrics.control.compact = 28.0f;
    metrics.control.menuItem = 34.0f;
    metrics.control.field = tokens.metrics.controlHeight;
    metrics.control.segmented = tokens.metrics.fieldHeight;
    metrics.control.input = tokens.metrics.controlHeight;
    metrics.control.control = tokens.metrics.fieldHeight;
    metrics.control.large = tokens.metrics.fieldHeight;
    metrics.control.switchWidth = 42.0f;
    metrics.control.navigation = tokens.metrics.navItemHeight;
    metrics.control.scrollbar = 8.0f;

    tokens.panelShadow = {
        true,
        {0.0f, 2.0f},
        8.0f,
        0.0f,
        tokens.color.shadow,
    };
    tokens.dialogShadow = {
        true,
        {0.0f, 6.0f},
        20.0f,
        0.0f,
        tokens.color.dialogShadow,
    };
    return tokens;
}

}  // namespace app::ui
