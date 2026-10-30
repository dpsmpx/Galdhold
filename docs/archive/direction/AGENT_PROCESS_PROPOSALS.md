# Предложения по процессу работы ИИ-агента над Galdhold

> **В архиве с 30 октября 2026** (ответ автора В13 аудита AA-готовности, `docs/direction/DECISIONS.md`, история): опорой для решений не служит; опись — `docs/archive/README.md`.

> Текст передан автором 3 октября 2026 и записан как есть, без правок.
> Задача — изучить и применить до выпуска первой версии 1 (поставлена
> автором 3 октября 2026): `ROADMAP/ROADMAP.md`, «Процесс работы
> ИИ-агента: предложения автора». Там же — сверка с
> `docs/direction/DECISIONS.md` и `CLAUDE.md` (3 октября 2026): шесть
> расхождений с правилами `CLAUDE.md` на решение автора, поправки к
> цифрам и шаги в порядке выгоды. Это материал, а не правило: правилом
> предложение становится правкой `CLAUDE.md`.
>
> **Применено (3–24 октября 2026), все девять шагов.** Шаги 1, 5–8 —
> правила `CLAUDE.md` и `docs/PROCESS.md`; 2, 4, 9 — `affected.py`,
> `brief.py`, `lookup.py`; 3 — `scope_check.py` и хук правки: по 13 PR
> около 17 найденных файлов вне границ, лишних нет, поэтому хук не
> блокирует, а просит записать причину (ответ автора 24 октября 2026,
> `DECISIONS.md`, история). Итоговый замер (24 октября 2026,
> `tools/hostcheck/pr_stats.py`; цифры — ROADMAP 3.1.2): переделок по
> коммитам меньше не стало (в PR одного размера медиана 1,00–1,03 →
> 1,07–1,12); лишних файлов вне границ `scope_check.py` не находит; а
> `main` не краснеет после вливания с поручения 12 октября о полном
> hostcheck перед вливанием (правило «Когда проверки», не шаг разбора).

---

Обработка заняла 3m 34s

Да. Я сопоставил свежие рекомендации Anthropic по Claude Code и agentic coding с исследованиями 2026 года по ошибочным правкам уже исправленного кода, контекстным файлам и long-horizon агентам, а затем наложил это на состояние Galdhold на b32e4d3.

Главный вывод: следующий большой прирост скорости даст не уменьшение “думания” Claude, а перенос части контроля из модели в детерминированные правила репозитория. Сейчас у тебя уже хороший процесс, но значительная часть защиты всё ещё находится в тексте CLAUDE.md, то есть решение о том, соблюдать её или нет, фактически оставлено модели. При этом .claude/settings.json пока содержит только SessionStart-hook. [CLAUDE.md на b32e4d3](https://github.com/dpsmpx/Galdhold/blob/b32e4d3/CLAUDE.md?utm_source=chatgpt.com) [.claude/settings.json на b32e4d3](https://github.com/dpsmpx/Galdhold/blob/b32e4d3/.claude/settings.json?utm_source=chatgpt.com)

1. Самый важный антигаллюцинационный механизм: fix / verify / abstain

Это особенно хорошо подтверждено свежим исследованием ETH Zürich/SRI Lab. В тесте из 200 задач агенты часто пытались менять код, который уже был исправлен. Sonnet 4.6 в Claude Code оставлял код нетронутым только в 65% таких случаев. Когда агенту явно разрешили успешный сценарий «проблемы уже нет → ничего не менять», показатель вырос до 80,5%. При этом простая инструкция «сначала воспроизведи» без явного разрешения воздержаться такой пользы не дала. 

Для Galdhold это очень актуально, потому что код развивается быстро, есть параллельные PR и одновременно много старой документации. Ровно такая среда порождает ситуацию:

> «Задача выглядит незаконченной» → Claude начинает реализовывать → выясняется, что система уже есть под другим именем/в другой подсистеме → появляются дублирование и лишний рефакторинг.



Поэтому в глобальный протокол я бы добавил:

BEFORE CHANGING CODE

1. Verify that the requested behavior/problem is actually absent in the
   current repository state.
2. Read the relevant implementation, tests and recent history.
3. Reuse an existing system if it already provides the required behavior.
4. If the task is already satisfied, or the reported problem is no longer
   present, STOP and make no code changes.
5. Do not create a second implementation merely because the existing one
   uses a different name, file or abstraction.

Это одна из самых сильных защит именно от неоправданной работы, а не только от фактических галлюцинаций.


---

2. У тебя должен появиться явный «контракт задачи»

Сейчас Claude получает большой контекст проекта, а потом сам определяет границы конкретной работы. Лучше дать ему пять жёстких полей:

TASK CONTRACT

Goal:
[один проверяемый результат]

In scope:
[что можно менять]

Out of scope:
[что не трогать]

Definition of Done:
[конкретные условия завершения]

Validation:
[targeted / full / device / visual]

No-op is valid:
If the goal is already satisfied, do not change the code.

Особенно важен Out of scope.

Например, для задачи по жителям:

In scope:
- settlement resident activity selection
- resident presentation/materialization

Out of scope:
- combat
- inventory
- rendering architecture
- save format
- unrelated refactors
- future kingdom/co-op systems

Это резко уменьшает вероятность типичного agent behavior:

> «Я уже в settlement.cpp, поэтому заодно исправлю архитектуру событий, переименую пару классов, вынесу helper и обновлю три документа».



Anthropic отдельно рекомендует не давать агенту уходить в дополнительные рефакторы, будущую гибкость и одноразовые абстракции. 


---

3. Нужен не запрет на изменения, а автоматический scope guard

Это следующий шаг после промптов.

Идея:

task start SHA = X
allowed paths = [...]

Перед коммитом инструмент вычисляет:

git diff X..HEAD --name-only

и проверяет:

changed file ∈ allowed paths

При постороннем файле:

SCOPE VIOLATION
Unexpected files:
  docs/...
  render/...
Task allowed:
  game/settlement/...

И тогда Claude обязан либо:

1. удалить лишнее;


2. объяснить, почему файл действительно необходим;


3. запросить расширение области.



Почему именно так

Не стоит сразу делать жёсткий PreToolUse-запрет на всё подряд. Он может сам стать источником ложных срабатываний.

Лучший порядок:

фаза 1: scope-check только обнаруживает отклонение;

фаза 2: после накопления статистики — блокирующий hook для наиболее стабильных случаев.

Claude Code уже поддерживает PreToolUse, который способен разрешать, блокировать или запрашивать подтверждение перед Edit, Write, Bash и другими инструментами. 

Это принципиально лучше, чем ещё десять абзацев в CLAUDE.md: правило перестаёт зависеть от того, насколько хорошо модель его соблюдает.


---

4. Самая полезная техническая оптимизация для твоего hostcheck: --affected

Это, на мой взгляд, один из самых практичных резервов.

Сейчас у тебя есть огромный полный набор проверок, причём полный прогон занимает примерно 23 минуты. При этом многие изменения объективно не требуют всей системы.

Я бы добавил:

./tools/hostcheck/run.sh --affected

Алгоритм:

изменённые файлы
      ↓
определение подсистемы
      ↓
минимально достаточная проверка
      ↓
неизвестный случай → FULL CHECK

Например:

Изменение	Обычная проверка

только docs	doc/link consistency
TOML content	parser/schema/game checks
UI	UI snapshot + relevant game checks
один gameplay subsystem	соответствующая game-подгруппа
engine subsystem	engine checks
shaders/render	shader + renderer validation
save/load	соответствующая save/game проверка
core/*.h	полный check
build/CMake/CI	полный check
Vulkan/platform/threading	полный check


Критически важное правило:

неизвестное изменение → полный check.

Тогда --affected не превращается в опасную эвристику «мы решили, что этот тест вроде не нужен».

И ещё важнее: --affected должен печатать Claude краткий результат, а полный лог писать в файл:

Affected checks: PASS
Engine: 31/31
Game: 214/214
Shader: 8/8
Log: build/logs/check-<sha>.log

А при ошибке:

Affected checks: FAIL
First failure:
game/resident_test.cpp:412
Assertion: ...
Last 80 log lines:
...

Это напрямую соответствует современным рекомендациям по tool design: агенту нужен высокосигнальный, компактный ответ, а не несколько тысяч строк низкоуровневого вывода. 


---

5. Полный check каждые 5 задач — оставить, но сделать его частью автомата

Предыдущая идея у тебя правильная.

Я бы закрепил:

Обычная задача

targeted validation
↓
commit

Каждая 5-я обычная кодовая задача

targeted validation
↓
full hostcheck
↓
commit / continue

Немедленно полный check

Для:

build / CMake / CI
shared headers
core memory/threading
save/load
world state
Vulkan/shaders
platform layer
dependencies
major refactor

Перед merge

full hostcheck

Перед release

full hostcheck
+ Android device matrix
+ Windows
+ required E2E/visual checks

Причём я бы не считал doc-only задачи в пятёрку. Иначе можно потратить полный 23-минутный прогон только потому, что Claude пять раз правил текст.


---

6. Очень важная защита: «красный baseline не принадлежит текущей задаче»

Это отдельный антигаллюцинационный механизм, которого сейчас явно не хватает.

Сценарий:

Claude изменил settlement
↓
test падает
↓
Claude считает, что это его ошибка
↓
начинает исправлять ещё 5 файлов
↓
через час оказывается, что test уже падал до начала работы

Поэтому:

If a relevant check is already failing before modification,
classify it as PRE-EXISTING until proven otherwise.
Do not expand task scope to repair unrelated baseline failures.

Для дешёвых targeted checks можно делать baseline перед изменением.

Для дорогих — достаточно последнего зелёного commit/CI или уже известного состояния.

Это особенно важно для Galdhold с несколькими параллельными ветками.


---

7. После выполнения DoD Claude должен останавливаться

Это звучит банально, но это один из главных источников перерасхода.

Нужна жёсткая строка:

STOP CONDITION

When the Definition of Done is satisfied and required validation passes:
STOP.

Do not:
- improve nearby code;
- refactor unrelated code;
- add future-proofing;
- add extra configurability;
- update unrelated docs;
- choose the next roadmap task;
- create cleanup work “while you are here”.

Anthropic отдельно предупреждает о склонности моделей к overengineering и рекомендует минимально необходимое решение, без дополнительных абстракций и будущей гибкости. 

И здесь есть важный нюанс: не стоит вместо этого просить Claude делать по три дополнительных self-review цикла. В актуальной документации Anthropic отдельно указано, что для Opus 5 избыточные инструкции на самопроверку могут сами создавать дополнительное потребление токенов и задержки. Для твоего Opus 5.5 это повод именно измерить A/B, а не автоматически наращивать количество review-проходов. 

То есть:

одна хорошая targeted проверка > три ритуальных self-review.


---

8. Документацию стоит разделить по принципу «обновляется только при необходимости»

У Galdhold особенно большой скрытый резерв именно здесь.

Сейчас у тебя:

CHANGELOG.md ≈ 4,8 тыс. строк;

AI_ITERATIONS.md ≈ 2,7 тыс.;

ARCHITECTURE.md ≈ 2,5 тыс.;

много ROADMAP и аудитов.


Не нужно заставлять Claude читать и обновлять всё вокруг каждой технической задачи.

Нужна матрица:

Документ	Когда менять

DECISIONS.md	только изменение архитектурного решения
ROADMAP/	только изменение состояния/границ задачи
TODO.md	только новый/закрытый реальный хвост
ARCHITECTURE.md	только если описание текущего устройства действительно изменилось
CHANGELOG.md	релиз/значимый milestone
AI_ITERATIONS.md	только если этот журнал действительно нужен
docs/audits/	отдельный audit task
docs/archive/	только архивирование


Это убирает огромное количество «агентской документационной работы ради работы».

При этом архивы не должны входить в обычный context path. Текущий CLAUDE.md уже говорит, что они не являются источником текущих решений; это стоит превратить в более жёсткое operational rule.


---

9. Контекст CLAUDE.md нужно не расширять, а сделать более точным

Исследование SRI/ETH Zürich показало неприятную вещь: repository context files не гарантируют улучшения качества и в их эксперименте увеличивали inference cost более чем на 20%, одновременно стимулируя более широкое исследование репозитория. Другое исследование того же направления получало эффективность наоборот в плюс на части задач. Практический вывод не «убрать CLAUDE.md», а держать его минимальным и содержащим только то, что агент сам не может надёжно вывести из репозитория. 

Для твоего проекта это означает:

В root CLAUDE.md должны остаться

архитектурные инварианты;

запреты;

security/originality;

source-of-truth hierarchy;

validation policy;

commit/PR policy;

критерии escalation;

правило fix/verify/abstain;

правило stop.


Не стоит там разрастаться

подробным описанием каждой системы;

историей изменений;

подробностями уже существующих механизмов;

длинными объяснениями roadmap;

примерами, которые агент может найти через код.


Для path-specific вещей лучше использовать вложенные CLAUDE.md только там, где это действительно полезно. Claude Code поддерживает project subagents и иерархические инструкции; при этом избыточное дублирование лучше не создавать. 


---

10. Специализированный read-only reviewer — но только на checkpoint

Здесь не нужен второй полноценный Claude после каждой задачи.

Нужен один специализированный subagent:

checkpoint-reviewer

и ему разрешены только:

Read
Glob
Grep

либо безопасный диагностический набор.

Его задача:

1. Проверить task contract.
2. Проверить diff.
3. Проверить выход за scope.
4. Проверить соблюдение DECISIONS.
5. Найти дублирование существующей системы.
6. Проверить, что DoD действительно выполнен.
7. Не исправлять код.

Запускать:

каждые 5 задач
или
на high-risk task
или
перед merge

Claude Code официально поддерживает project subagents с ограничением инструментов и отдельными режимами работы. 

Это намного безопаснее, чем запускать второго агента постоянно.


---

11. Для сложных задач лучше выбирать уровень «усилия» модели

В актуальных рекомендациях Anthropic для новых моделей, включая Opus 5.5, прямо указано использовать более низкий уровень thinking effort, когда важны стоимость и задержка. 

Для твоего процесса логично ввести три класса:

Routine

локальный TOML
маленький UI fix
документация
однофайловый bugfix

→ низкое/среднее усилие.

Systemic

settlement
NPC behavior
quest
generation
content pipeline

→ среднее/высокое.

High-risk

Vulkan
save/load
threading
memory
core
platform
Windows
build
major refactor

→ высокое.

Это намного эффективнее, чем заставлять каждую мелкую задачу проходить через одинаковый максимальный режим.


---

12. Ещё одна сильная вещь: «инструмент сначала, модель потом»

При нынешних объёмах Galdhold часть работы Claude тратит не на решение задачи, а на поиск:

> где символ?
какой тест?
какой файл главный?
кто вызывает эту функцию?
что изменилось недавно?



Это можно частично превратить в детерминированные команды.

Например:

tools/ai/find-symbol
tools/ai/affected-check
tools/ai/scope-check
tools/ai/recent-changes
tools/ai/check-summary

Особенно полезен:

tools/ai/recent-changes <path>

который кратко выдаёт:

file
↓
last 5 relevant commits
↓
active branch changes
↓
open PR touching file

Тогда модель не должна сама многократно собирать эту информацию.

Это хорошо совпадает с рекомендациями Anthropic по agent tools: инструменты должны возвращать компактную релевантную информацию, а не заставлять модель самостоятельно разгребать большой объём низкоуровневых результатов. 


---

13. Отдельно запретить «галлюцинации окружения»

Очень частая причина огромного перерасхода:

команда не сработала
↓
Claude предполагает, что код сломан
↓
меняет код

Нужно правило:

TOOL FAILURE ≠ CODE FAILURE

Before changing source because a command failed:
- inspect exit code;
- identify whether failure is environment/tool/dependency/build-state;
- do not modify source to compensate for an infrastructure failure.

Для Galdhold это особенно важно из-за:

Android SDK/NDK;

Windows toolchain;

lavapipe;

Vulkan layers;

glslc;

Wine;

ручного APK build;

device-only validation.


Такой guardrail часто экономит больше времени, чем очередной дополнительный тест.


---

14. Визуальные задачи нужно проверять именно визуально

Для renderer/UI:

unit tests PASS
≠
visual task PASS

Anthropic в исследованиях долгоживущих агентов также отмечала проблему, когда агент считает задачу завершённой по unit tests, хотя end-to-end поведение не проверялось. Инструменты для прямой проверки результата находят ошибки, которых обычные тесты не видят. 

У тебя для этого уже есть хороший фундамент:

uishot;

Vulkan polygon;

игровые кадры;

устройства;

performance logs.


Поэтому надо не увеличивать общее количество тестов, а привязать правильный тип проверки к типу задачи.


---

15. Что я бы изменил в самом процессе Galdhold

Я бы перевёл его в такую схему:

USER TASK
   ↓
TASK CONTRACT
   ↓
VERIFY CURRENT STATE
   ├─ already correct → NO-OP + report
   └─ actually missing
          ↓
CHECK RECENT HISTORY
          ↓
DEFINE SCOPE
          ↓
IMPLEMENT ONLY SCOPE
          ↓
TARGETED CHECK
          ↓
SCOPE CHECK
          ↓
COMMIT
          ↓
task #1 ... #5
          ↓
FULL HOSTCHECK
          ↓
READ-ONLY CHECKPOINT REVIEW
          ↓
continue

А для high-risk:

TASK
 ↓
TARGETED CHECK
 ↓
IMPLEMENT
 ↓
TARGETED CHECK
 ↓
FULL HOSTCHECK
 ↓
DEVICE/E2E if required


---

16. Самый важный принцип: часть решений должна стать fail-closed

Сейчас:

> Claude решает, достаточно ли было проверить.



Нужная архитектура:

> Claude предлагает действия, а репозиторий ограничивает допустимое поведение.



То есть:

Сейчас	После улучшения

prompt говорит не трогать лишнее	scope-check обнаруживает лишние файлы
Claude решает, какой check нужен	--affected маршрутизирует check
Claude решает, нужен ли full check	cadence + high-risk rules
Claude решает, есть ли проблема	verify/reproduce/abstain
Claude решает, завершена ли задача	DoD + проверки
Claude может читать огромные логи	summary tool выдаёт только сигнал
Claude сам ищет контекст	специальные query tools
Claude может выбрать следующую задачу	STOP condition


Именно это является следующим качественным шагом твоего подхода.


---

Что даст наибольший эффект именно у тебя

Я бы внедрял не всё сразу, а в таком порядке:

1. Fix / Verify / Abstain + Stop condition.
Практически бесплатно по разработке и непосредственно лечит hallucinated work. Исследование SRI даёт для этой техники наиболее прямое эмпирическое подтверждение. 

2. hostcheck --affected, причём unknown → full.
Это главный резерв времени после перехода на full-check раз в 5 задач.

3. Scope-check по изменённым файлам.
Сильно сокращает «раз уж я здесь…».

4. Compact check output.
Снижает количество контекстных токенов и повторного разбора логов.

5. Baseline/red-state protocol.
Не позволяет Claude чинить чужую или уже существующую поломку.

6. Read-only checkpoint reviewer раз в 5 задач.

7. Сжатие root CLAUDE.md вместо его дальнейшего роста.

8. Разные уровни thinking effort для routine/systemic/high-risk задач.


---

И главное

При твоём текущем масштабе проблема уже не выглядит как «Claude иногда галлюцинирует». Она становится гораздо точнее:

Claude может быть слишком продуктивным в неправильном направлении.

Это сложнее, чем обычная фактическая галлюцинация, потому что результат часто компилируется и даже проходит тесты.

Поэтому следующий уровень твоего процесса должен оптимизировать не:

> «Как сделать Claude умнее?»



а:

> «Как сделать так, чтобы даже достаточно ошибившийся Claude не мог далеко уйти от заданной траектории?»



Для Galdhold это особенно хорошо реализуемо, потому что у тебя уже есть Git, PR, CLAUDE.md, DECISIONS.md, hostcheck, targeted engine/game checks, реальные устройства и чёткий roadmap. То есть большая часть необходимой инфраструктуры уже существует; осталось связать её в детерминированный контур управления агентом.
