/******************************************************************************
    Copyright (C) 2026 by Daniil Nabiulin

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
******************************************************************************/

#pragma once

#include <QColor>
#include <QMargins>
#include <QString>

struct OverlayAppearance {
    QColor textColor{Qt::white};
    QColor backgroundColor{Qt::black};
    QString fontPath;
    QMargins margins{9, 9, 9, 9};
    int fontSize = 22;
    int cornerRadius = 8;
    int alignment = 1;
    bool fontSizeAuto = false;
    bool showSource = false;
    bool showOriginal = false;
    bool showTranslatorName = false;
};
