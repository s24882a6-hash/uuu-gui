# Иконка UUU Flash Tool

Основной оригинал — [UUUFlashTool.svg](UUUFlashTool.svg). Это утверждённые три вложенные `u` с равными зазорами, свечением и мягким верхним бликом. За округлой чёрной плиткой фон прозрачный.

По краю плитки добавлена светло-серая обводка `#bbbbbb` без прозрачности, толщина 6 px на холсте 1024 px. Обводка расположена внутри границ плитки `(40,40)–(984,984)` и сохраняет их радиус 200 px. Её мягкое свечение направлено внутрь: два слоя Gaussian blur (24 px / 45% и 8 px / 55%) обрезаны по форме плитки, поэтому за пределами иконки фон остаётся прозрачным.

Базовая геометрия на холсте 1024 px: штрих 44 px, чистый зазор 32 px по прямым и дугам, шаг осей 76 px, радиусы 232/156/80 px. Центры левых дуг `(470,522)`, правых `(554,522)`. При правках формы сохранять общий центр соответствующих дуг и менять радиусы на тот же шаг, что и координаты стоек.

Композиция масштабирует знак вместе со свечением в 1.08 раза и переносит его геометрический центр `(512,503)` в центр плитки `(512,512)`. Отступы от чётких штрихов до плитки сверху и снизу равны 177.16 px. Границы штрихов: `(192.32,217.16)–(831.68,806.84)`. Итоговая толщина 47.52 px, зазор 34.56 px, радиусы 250.56/168.48/86.4 px. Единое масштабирование сохраняет параллельность дуг. Метрики также записаны в SVG в `layout-metrics`; для macOS вся плитка равномерно вписывается в её собственные поля.

## Платформы

| Платформа | Ресурс | Подключение |
| --- | --- | --- |
| macOS | `UUUFlashTool.icns` | Копируется в `Contents/Resources`; указан в `CFBundleIconFile`. |
| Windows | `UUUFlashTool.ico` | 15 кадров RGBA 32-bit, подключены через `UUUFlashTool.rc`. |
| Linux | `png/*.png` | CMake устанавливает PNG в `share/icons/hicolor/<size>x<size>/apps/UUUFlashTool.png` и `.desktop` в `share/applications`. |
| Android | `android/res/mipmap-*`, `android/res/drawable/ic_launcher_*`, `mipmap-anydpi-v26/ic_launcher.xml` | Adaptive icon для API 26+ (фон во весь 108 dp, монограмма в 66 dp safe zone, monochrome-слой для themed icons) и legacy PNG 48–192 px для API 24–25. |

macOS получает обычные и Retina-слоты 16, 32, 128, 256, 512 pt: десять PNG от 16 до 1024 px. [Формат iconset Apple](https://developer.apple.com/library/archive/documentation/Xcode/Reference/xcode_ref-Asset_Catalog_Format/IconSetType.html), [конвертация через iconutil](https://developer.apple.com/library/archive/documentation/GraphicsAnimation/Conceptual/HighResolutionOSX/Optimizing/Optimizing.html). Для существующего Qt/CMake bundle сохранён формат ICNS. Текущие [Apple HIG](https://developer.apple.com/design/human-interface-guidelines/app-icons/) также допускают несоставное изображение; миграция в Icon Composer не требуется для этой замены.

`UUUFlashTool-macos.svg` автоматически строится из основного SVG: вся композиция равномерно масштабируется, плитка занимает 824 px с прозрачными полями по 100 px. Это сохраняет размер плитки прежней macOS-иконки проекта относительно других значков Dock. Пропорции букв, свечения и блика масштабируются вместе.

Windows ICO содержит 16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 128 и 256 px. Каждый кадр отрисован из SVG отдельно. Набор включает минимальные размеры и дополнительные масштабы DPI из [рекомендаций Microsoft](https://learn.microsoft.com/en-us/windows/apps/design/iconography/app-icon-construction).

Для Linux экспортированы PNG 16, 20, 22, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 128, 256, 512 и 1024 px. PNG — рекомендуемый растровый формат; `hicolor` — стандартное место для значков приложений, включая обязательный минимум 48 px: [freedesktop Icon Theme Specification](https://specifications.freedesktop.org/icon-theme/latest/). AppImage использует тот же кадр 256 px; deb/rpm включают весь установленный набор.

## Android

Иконка генерируется из того же [UUUFlashTool.svg](UUUFlashTool.svg) (`icons/generate.py`):

- `android/res/drawable/ic_launcher_background.xml` — вектор 108×108 dp: тёмный градиент плитки на весь холст без скруглений (маску задаёт лаунчер).
- `android/res/drawable/ic_launcher_foreground.xml` — вектор 108×108 dp с тремя U; монограмма шириной 56 dp отрисована вокруг центра и целиком лежит в безопасной зоне 66 dp, без плитки, рамки и свечения.
- `android/res/drawable/ic_launcher_monochrome.xml` — тот же знак одним цветом для themed icons Android 13+.
- `android/res/mipmap-anydpi-v26/ic_launcher.xml` — `<adaptive-icon>` со всеми тремя слоями.
- `android/res/mipmap-{mdpi..xxxhdpi}/ic_launcher.png` — legacy-растр 48–192 px (API 24–25) из `UUUFlashTool-android.svg`, где плитка равномерно растянута на 1024 px.

## Qt

Windows и Linux загружают все PNG-размеры в QIcon. Это сохраняет эффекты независимо от версии SVG-рендерера. В Qt поддержка SVG-фильтров ограничена, и часть появилась только в Qt 6.7; см. [Qt SVG Extended Features](https://doc.qt.io/qt-6/svgextensions.html). macOS использует значок bundle, без подмены оконной иконкой. Для Linux задано имя desktop-файла `UUUFlashTool`, чтобы оболочка могла сопоставить окно с установленным `.desktop`.

## Пересборка ресурсов

Нужны Python 3, `rsvg-convert` (librsvg), `magick` (ImageMagick). На macOS для ICNS используется системный `iconutil`.

```sh
sh icons/generate.sh
```

Скрипт обновляет macOS SVG, PNG, ICO и, если доступен iconutil, ICNS. Для CI macOS без ImageMagick:

```sh
sh icons/generate.sh --macos-only
```

Итоговые ресурсы хранятся в репозитории: обычная сборка приложения не требует графических конвертеров.
