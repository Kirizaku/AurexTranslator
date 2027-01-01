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

#include <iterator>
#include "deeplweb.h"
#include "deeplweblanguages.h"
#include "googleweb.h"
#include "googleweblanguages.h"
#include "bingweb.h"
#include "bingweblanguages.h"
#include "yandexweb.h"
#include "yandexweblanguages.h"

struct WebTranslatorInfo
{
    const char *key;
    const char *name;
    const char *defaultTarget;
    const WebTranslatorLanguage *begin;
    const WebTranslatorLanguage *end;
    void (*translate)(CdpBrowserTab &, const QString &, const QString &, const QString &, std::function<void(TranslationResult)>);
    QString (*normalizeLanguage)(QString, bool) = nullptr;
};

inline constexpr WebTranslatorInfo webTranslators[] = {
    {"google_web", "Google Web", "en", std::begin(googleWebLanguages), std::end(googleWebLanguages), GoogleWeb::translate},
    {"deepl", "DeepL Web", "en-US", std::begin(deepLWebLanguages), std::end(deepLWebLanguages), DeepLWeb::translate, DeepLWeb::normalizeLanguage},
    {"bing_web", "Bing Web", "en", std::begin(bingWebLanguages), std::end(bingWebLanguages), BingWeb::translate},
    {"yandex_web", "Yandex Web", "en", std::begin(yandexWebLanguages), std::end(yandexWebLanguages), YandexWeb::translate},
};
