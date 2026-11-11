# Настройки игрока: опись

Все настройки игры — один файл `settings.cfg` в каталоге данных
(`config::Settings`, `config/settings.h`; графика — его часть,
`config::GraphicsSettings`, `config/graphics.h`). Опись составлена для
ROADMAP 4.2 «Полировка шрифтов и настроек», шаг 2: что есть, в каких
пределах, что по умолчанию и куда влияет. Что делает каждое значение
графики и как устроены пресеты, автонастройка и тяжёлая нагрузка —
[`GRAPHICS_SETTINGS.md`](./GRAPHICS_SETTINGS.md).

## Правила файла

- **Формат** — `ключ=значение`, по строке на ключ, разделы `[Input]`,
  `[UI]`, `[Audio]`, `[Game]`, `[Graphics]`, `[Render]` — для глаз:
  читатель их пропускает. Пробелы по краям не значат ничего;
  комментарии — `#` и `;`.
- **Запись целиком или никак**: через временный файл, который подменяет
  старый (`Settings::save`); неудачная запись старый файл не трогает
  (`testResumeLeavesNoGhosts`, раздел 3).
- **Чтение**: неизвестный ключ пропускается; значение, которое не
  читается (текст вместо числа, неизвестное слово), оставляет поле
  прежним; число вне пределов приводится к ним, NaN — к значению по
  умолчанию (`Settings::clamp`, `GraphicsSettings::clamp`). Пределы
  дробных полей — один список на `clamp` и `isValid`: что приводится,
  то и проверяется.
- **Пресет графики прав**: после чтения выбранный пресет задаёт свои
  поля, разошедшиеся с ним значения (правка руками) возвращаются к его
  значениям; личные (угол обзора, яркость, синхронизация, динамическое
  разрешение) остаются из файла.
- **Первый запуск** (файла нет) — High с автонастройкой; мини-замер
  устройства пишет предел дальности и потолок памяти мира один раз.
- **Совместимость**: до выпуска 1.0 старых ключей и
  форматов игра не читает (`CLAUDE.md`, «Совместимость»).
- **Проверки**: `testSettingsEveryKey` — ключи берутся из записанного
  файла, в каждый — 13 видов мусора (nan, inf, 1e30, текст, пусто), и
  после чтения всё в пределах; умолчания первого запуска `clamp` не
  меняет; набор «всё не по умолчанию» пишется и читается обратно тем же
  файлом. Графика — `testGraphicsSettingsModel`. Сочетания и смены
  настроек посреди игры — шаг hostcheck «Сочетания настроек»
  (`config::SettingsSweep`, `docs/ARCHITECTURE.md`, «Сочетания
  настроек»).

## Управление — вкладка «Управление», раздел `[Input]`

| ключ | поле | пределы | по умолчанию | куда влияет |
|---|---|---|---|---|
| `camera_sensitivity` | `cameraSensitivity` | 0,1 … 5,0 | 1,2 | поворот взгляда пальцем и мышью |
| `camera_distance` | `cameraDistance` | 1 … 10 блоков | 5,5 | камера от третьего лица (щипок), не в меню |
| `invert_x`, `invert_y` | `invertX`, `invertY` | да / нет | нет | поворот взгляда |
| `joystick_left` | `joystickLeftHanded` | да / нет | да | сторона джойстика; HUD у левши отражается (Р16) |
| `joystick_radius` | `joystickRadius` | 80 … 220 точек | 140 | джойстик |
| `joystick_deadzone` | `joystickDeadzone` | 0,05 … 0,40 | 0,15 | джойстик |
| `joystick_opacity` | `joystickOpacity` | 0,2 … 1,0 | 0,6 | джойстик |
| `button_scale` | `buttonScale` | 0,6 … 1,6 | 1,0 | экранные кнопки |
| `button_opacity` | `buttonOpacity` | 0,2 … 1,0 | 0,85 | экранные кнопки |
| `button_<N>_offset` | `buttonOffsetX/Y[N]` | −2 … 2 (NDC) каждая | 0, 0 | «Раскладка интерфейса»; N — `ButtonSlot` |
| `button_<N>_size` | `buttonSize[N]` | 0,6 … 1,6 | 1,0 | «Раскладка интерфейса» |
| `bind_key_<действие>`, `bind_pad_<действие>` | `inputBinds` | имя клавиши или кнопки | нет (раскладка по умолчанию) | «Клавиши и кнопки»; толкует `controls/bindings` |

## Интерфейс — вкладка «Интерфейс», раздел `[UI]`

| ключ | поле | пределы | по умолчанию | куда влияет |
|---|---|---|---|---|
| `ui_scale` | `uiScale` | 0,85 … 1,30 | 1,0 | весь интерфейс (`ui::theme::USER_SCALE_*`) |
| `ui_opacity` | `uiOpacity` | 0,4 … 1,0 | 1,0 | HUD |
| `show_fps` | `showFps` | да / нет | нет | служебная строка HUD |
| `show_coordinates` | `showCoordinates` | да / нет | нет | служебная строка HUD |
| `show_minimap` | `showMinimap` | да / нет | да | миникарта (3.3.9) |
| `hud_<N>_offset` | `hudItemX/Y[N]` | −4000 … 4000 точек холста | 0, 0 | «Раскладка интерфейса»; на экране элемент держит `HudLayout`; N — `HudItemSlot` |
| `hud_<N>_size` | `hudItemSize[N]` | 0,6 … 1,6 | 1,0 | «Раскладка интерфейса» |
| `show_target_outline` | `showTargetOutline` | да / нет | да | рамка прицела и обводка существ |
| `fullscreen` | `fullscreen` | да / нет | нет | только компьютер: окно без рамки, F11 |
| `window_width`, `window_height` | `windowW`, `windowH` | 640 … 16384, 360 … 16384 | 1280, 720 | только компьютер: размер окна в точках системы |
| `hud_hints_seen` | `hudHintsSeen` | биты | 0 | пройденные подсказки кнопок; не выбор игрока, «Сбросить всё» его не трогает |

## Звук — вкладка «Звук», раздел `[Audio]`

| ключ | поле | пределы | по умолчанию |
|---|---|---|---|
| `master_volume` | `masterVolume` | 0 … 1 | 1,0 |
| `music_volume` | `musicVolume` | 0 … 1 | 0,7 |
| `sfx_volume` | `sfxVolume` | 0 … 1 | 0,9 |

## Игра — вкладка «Игра», раздел `[Game]`

| ключ | поле | пределы | по умолчанию | куда влияет |
|---|---|---|---|---|
| `language` | `language` | `en`, `ru` | `en` | все тексты, сразу |
| `camera_shake` | `cameraShake` | 0 … 1 | 1,0 | сила тряски глаза от ударов (`render::Camera::addShake`); 0 — без тряски, доступность версии 1 (ответ автора В4) |
| `autosave_enabled` | `autosaveEnabled` | да / нет | да | автосохранение |
| `autosave_interval` | `autosaveInterval` | 60 … 900 с | 300 | автосохранение |
| `log_to_file` | `logEnabled` | да / нет | нет | журнал в файл; отчёт о падении пишется и без него |
| `last_profile`, `last_slot` | `lastProfile`, `lastSlot` | оба 0 … 2 или оба −1 | −1 | какой мир продолжить при запуске; не в меню |

«Сбросить всё» (строка заголовка настроек) возвращает значения по
умолчанию и пресет первого запуска; не трогает того, что не выбор
игрока: пройденные подсказки (`hud_hints_seen`), итог мини-замера и
какой мир продолжать (`last_profile`, `last_slot`).

## Графика — вкладка «Графика», раздел `[Graphics]`

Значения и их цена — [`GRAPHICS_SETTINGS.md`](./GRAPHICS_SETTINGS.md).
Применяются следующим кадром (`RenderSystem::applyGraphics`); что
требует пересборки ресурсов (сглаживание, разрешение, тени), рендер
пересобирает сам.

| ключ | поле | значения | по умолчанию (High) |
|---|---|---|---|
| `graphics_preset` | `preset` | `low`, `medium`, `high`, `maximum`, `custom` | `high` |
| `auto_tune` | `autoTune` | да / нет | да |
| `graphics_tune_depth` | `tuneDepth` | 0 … длина лестницы | 0 — сколько ступеней автонастройка держала снятыми |
| `fov` | `fov` | 50 … 100° | 70 (личное) |
| `render_scale` | `renderScale` | 50 … 100 %, шаг 5 | пресета |
| `view_distance` | `viewDistance` | 4 … предел устройства (не больше 32; «Дальше предела» — до 64) | пресета |
| `vsync` | `vsync` | да / нет | нет (личное) |
| `fps_limit` | `fpsLimit` | 0 (нет), 30, 60 | телефон — 60, компьютер — 0 (личное) |
| `brightness` | `brightness` | 0,80 … 1,20, шаг 0,05 | 1,0 (личное) |
| `dynamic_resolution` | `dynamicRes` | `off`, `balanced`, `performance` | `off` (личное) |
| `vegetation` | `vegetation` | `off`, `low`, `medium`, `high` | пресета |
| `vegetation_animation` | `vegetationAnim` | да / нет | пресета |
| `sky` | `sky` | `low`, `medium`, `high` | пресета |
| `particles` | `particles` | `off`, `low`, `medium`, `high` | пресета |
| `ambient_occlusion` | `ao` | `off`, `low`, `high` | пресета |
| `dynamic_lights` | `lights` | `off`, `low`, `high` | пресета |
| `shadows` | `shadows` | `off`, `low`, `medium`, `high` | пресета |
| `anti_aliasing` | `antiAliasing` | `off`, `fxaa`, `msaa2`, `msaa4` | пресета |
| `entity_distance` | `entityDistance` | `short`, `normal`, `long` | пресета |
| `object_detail` | `objectDetail` | `low`, `high`, `full` | пресета |
| `flora_far`, `shadow_flora` | `floraFar`, `shadowFlora` | да / нет | нет (да — у «Максимума») |
| `lod_distance` | `lodDistance` | 16 … 128, шаг 4 | 48 |
| `heavy_load` | `heavyLoad` | да / нет | нет — тяжёлая нагрузка, с подтверждением |
| `heavy_far_view`, `heavy_full_detail`, `heavy_live_water` | `heavyFarView`, `heavyFullDetail`, `heavyLiveWater` | да / нет | да — тумблеры под кнопкой тяжёлой нагрузки, действуют только при ней |
| `heavy_wide_world` | `heavyWideWorld` | да / нет | да — «Шире живой мир»; симуляция, баланс тот же (Р23) |
| `view_distance_limit`, `world_memory_mb`, `view_distance_far_limit`, `world_memory_far_mb` | итог мини-замера | 0 — замера не было; предел 12 … 32 (64) | пишутся один раз, не в меню |

## Диагностика — раздел `[Render]`, не в меню

Инструменты замера, а не выбор игрока: ставятся правкой файла или
hostcheck.

| ключ | поле | значения | по умолчанию |
|---|---|---|---|
| `debug_shading` | `debugShading` | 0 … 6 | 0 |
| `render_passes` | `renderPasses` | биты 0 … 63 | 63 |
| `gpu_pass_timing` | `gpuPassTiming` | да / нет | нет |
| `render_pass_sweep` | `renderPassSweep` | да / нет | нет |
| `graphics_ladder_sweep` | `graphicsLadderSweep` | да / нет | нет |
| `graphics_ladder_look` | `graphicsLadderLook` | да / нет | нет — сеанс замера идёт в своём мире и не сохраняет его |
| `exit_after_sweep` | `exitAfterSweep` | да / нет | нет |

## Зависимости и конфликты

- Пресет и параметры качества: любой параметр пресета, сменённый
  руками, переводит пресет в `custom`; выбор пресета задаёт поля.
- Автонастройка и страж 30 кадров снижают действующие настройки, не
  выбранные (`RenderSystem::effectiveGraphics`); при тяжёлой нагрузке и
  развёртках они молчат.
- Дальность: предел ползунка — итог мини-замера (`view_distance_limit`),
  при тумблере «Дальше предела» — свой (`view_distance_far_limit`).
- Синхронизация и частота экрана задают цель частоты кадров (Р15).
- Тумблеры тяжёлой нагрузки действуют только при самой кнопке
  (`Settings::wideWorld`).
- Левша: HUD и раскладка отражаются вместе (Р16), сдвиги в файле — как
  у правши.
- Баланс игры от настроек не зависит (Р23): густота тварей, их сила,
  урон и награды — одни при любой графике, нагрузке и дальности.
