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

#include "overlayicons.h"

#include "src/utils/overlay_protocol.h"

#include <QSvgRenderer>
#include <QImage>
#include <QPainter>

QByteArray overlayIconMasks(int size)
{
    // by AT_OVERLAY_ICON_*
    static const char *const kFiles[AT_OVERLAY_ICON_COUNT] = {
        ":/icons/3rdparty/icons/box-align-top-left.svg",   // OCR_ZONE
        ":/icons/3rdparty/icons/box-margin.svg",           // IGNORE_ZONE
        ":/icons/3rdparty/icons/copy.svg",                 // COPY
        ":/icons/3rdparty/icons/history.svg",              // HISTORY
        ":/icons/3rdparty/icons/eraser.svg",               // CLEAR
        ":/icons/3rdparty/icons/reload.svg",               // RETRANSLATE
        ":/icons/3rdparty/icons/vaccine.svg",              // INJECT
        ":/icons/3rdparty/icons/gauge.svg",                // SPEED
        ":/icons/3rdparty/icons/text-recognition.svg",     // HOOK_SELECT
        ":/icons/speech-on.svg",                           // SPEECH_ON
        ":/icons/speech-off.svg",                          // SPEECH_OFF
        ":/icons/3rdparty/icons/player-play.svg",          // SPEAK
        ":/icons/3rdparty/icons/player-stop.svg",          // STOP
        ":/icons/3rdparty/icons/settings.svg",             // SETTINGS
        ":/icons/3rdparty/icons/square-x.svg",             // DONE
    };

    QByteArray masks;
    masks.reserve(AT_OVERLAY_ICON_COUNT * size * size);

    for (const char *file : kFiles) {
        QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            QSvgRenderer svg(QString::fromLatin1(file));
            svg.render(&painter, QRectF(0, 0, size, size));
        }
        image = image.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                masks.append(char(qAlpha(image.pixel(x, y))));
            }
        }
    }
    return masks;
}
