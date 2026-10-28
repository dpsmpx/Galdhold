# SETL — поселения, экономика, симуляция вне загрузки
Статус: в работе
Ревизия: b08a9514 · начато: 28 октября 2026

## 1. Область и источники

Код (пути от `app/src/main/cpp/src/`):

- `settlement/` — `settlement`, `stocks`, `profession`, `event`,
  `situation`, `memory`, `gather`;
- `trade/`, `factions/`, `npc/gather_world`, `items/currency`;
- догон после отсутствия и материализация жителей (шаг 3.9 этапа 3).

Контент (`app/src/main/data/content/`): `stocks.toml`,
`professions.toml`, `gathering.toml`.

Документы: `docs/WORLD_SIMULATION.md`; задачи ROADMAP «Повседневная
жизнь жителей», «Начальные запасы жителей», «Хозяева общих построек»,
«Собирательство», «Повышение связности систем»;
`docs/audits/COHERENCE_AUDIT_V1.md`. Решения — `DECISIONS.md` (Р3, Р4,
Р7, Р8, Р10, Р19, Р23).

## 2. Покрытие

(заполняется по ходу)

## 10. Журнал работы

- Шаг 1: прочитаны методика, постановка, `CLAUDE.md`, нужные Р из
  `DECISIONS.md`. Создан файл отчёта.
- Осталось: чтение кода `settlement/`, `trade/`, `factions/`,
  `npc/gather_world`, `items/currency`; контент; документы; находки.
- 28.10 (продолжение, второй агент): перечитаны методика, постановка,
  `DECISIONS.md` (Р0–Р11, Р19, Р22, Р23, разделы 1, 3–7), отчёты SAVE
  (находки, разделы 6–9) и INTEG (находки, разделы 6–12). Принято из
  INTEG и SAVE: `stocks.cpp`, `profession.cpp`, догон и `deviationOf`
  после загрузки, агрегат без угроз (INTEG-009), источник события
  (INTEG-011), мост сбора (INTEG-010), длинный догон по суткам (PERF),
  отбитое нападение и логово (`COHERENCE_AUDIT_V1.md` §3 п. 5). Код
  между `b08a9514` и головой ветки не менялся (`git diff --stat
  b08a9514 HEAD -- app/` пуст).
