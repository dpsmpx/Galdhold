# PROG — прогрессия, предметы, ремесло, игрок, баланс
Статус: в работе
Ревизия: b08a9514 · начато: 2026-10-28

## 1. Область и источники

Постановка — `_TASKS.md`, раздел «PROG».

- Код (от `app/src/main/cpp/src/`): `items/` (`item_def`, `item_stack`,
  `inventory`, `tools`, `item_use`, `item_pickup`, `throwable`,
  `loot_table`, `gathering`, `currency`, `item_models`), `crafting/`
  (`crafting`, `recipe`), `progression/` (`progression`, `attributes`,
  `skill_tree`, `abilities`, `resource_regen`), `player/` (`player`,
  `player_command`, `screen_action`, `gesture`, `player_rig`).
- Контент (от `app/src/main/data/content/`): `items.toml`,
  `weapons.toml`, `recipes.toml`, `treasures.toml`, `gathering.toml`;
  для сквозного баланса — `loot.toml`, `mobs.toml`, `stocks.toml`.
- Задачи ROADMAP: «Грузоподъёмность», «Автосортировка», «Магические
  артефакты», «Предметы с историей среза», 3.4.13 (рывок).
- Решения: Р3, Р7, Р8, Р19, Р23 (`docs/direction/DECISIONS.md`).

(Раздел дополняется по ходу работы.)

## 2. Покрытие — что прочитано полностью, выборочно, не прочитано

(в работе)

## 3. Состояние области

(в работе)

## 4. Критерии качества (AA) области

(в работе)

## 5. Находки

(в работе)

## 6. Связи с другими направлениями

(в работе)

## 7. Запросы на проверку запуском (для VAL)

(в работе)

## 8. Документы области — расхождения с кодом

(в работе)

## 9. Открытые вопросы

(в работе)

## 10. Журнал работы

- 2026-10-28: прочитаны `01-SCOPE-AND-METHOD.md`, постановка PROG,
  `CLAUDE.md`, нужные Р из `DECISIONS.md` (Р3, Р7, Р8, Р19, Р22, Р23).
  Создан файл отчёта.
- Осталось: весь код области, контент, документы, тесты, прошлые аудиты.
