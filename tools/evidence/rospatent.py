#!/usr/bin/env python3
"""Комплект для государственной регистрации программы для ЭВМ в Роспатенте.

docs/audits/PROTECTION_AUDIT.md, шаги 0.9 и 2.3: регистрация (ст. 1262
ГК РФ, пошлина 5 000 ₽) — сведения реестра считаются достоверными, пока
не доказано иное. Скрипт готовит то, что подаётся вместе с заявлением:

  * referat.txt — реферат: назначение, функции, тип ЭВМ, язык, ОС,
    объём;
  * deposit.pdf — депонируемые материалы в PDF/A: титульный лист
    (название, правообладатель, автор, версия) и фрагменты исходного
    текста с номерами страниц; титульный лист не нумеруется, но
    считается первым.

Код целиком не подаётся — фрагментов достаточно для идентификации, а
депонируемые материалы не публикуются (публикуется реферат).

    python3 tools/evidence/rospatent.py --holder "Фамилия Имя Отчество" \\
        --author "Фамилия Имя Отчество" [--name Galdhold] [--out build/rospatent]

Личные данные в репозиторий не попадают: результат — в build/ (не
отслеживается Git). Нужен LibreOffice (soffice) для PDF/A.
"""
import argparse
import datetime
import os
import subprocess
import sys
from xml.sax.saxutils import escape

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = 'app/src/main/cpp'
# Объём — исходный текст: C++, шейдеры, Java.
SIZE_DIRS = [SRC + '/src', SRC + '/shaders', 'app/src/main/java']

REFERAT_LIMIT = 900

# Фрагменты: файл и диапазон строк. Начало точки входа, ядро живого
# мира, генерация рельефа и шейдер — по ним программа узнаётся.
FRAGMENTS = [
    ('src/main.cpp', 1, 900),
    ('src/settlement/settlement.cpp', 1, 900),
    ('src/world/terrain.cpp', 1, 700),
    ('shaders/voxel.frag', 1, 400),
]


def git(*args):
    return subprocess.run(['git', '-C', PROJ, *args], capture_output=True, text=True,
                          check=True).stdout.strip()


# Всё — из коммита --commit, а не из рабочего дерева: пересборка
# комплекта «с тем же коммитом» (TODO.md, docs/PROVENANCE.md, §2.1)
# должна дать те же фрагменты и тот же объём, что в поданной заявке.
def source_size_kb(commit):
    total = 0
    for row in git('ls-tree', '-r', '-l', commit, '--', *SIZE_DIRS).splitlines():
        total += int(row.split()[3])     # <режим> blob <хеш> <размер>\t<путь>
    return total // 1024


def source_at(commit, rel):
    """Текст файла в коммите — без strip(), в отличие от git()."""
    return subprocess.run(['git', '-C', PROJ, 'show', f'{commit}:{rel}'], capture_output=True,
                          check=True).stdout.decode('utf-8', errors='replace')


def referat(name, holder, author, commit):
    kb = source_size_kb(commit)
    return f"""РЕФЕРАТ

Правообладатель: {holder}
Автор: {author}
Название: «{name}»
Аннотация: компьютерная ролевая игра с открытым трёхмерным воксельным
миром. Программа порождает из зерна мира рельеф, реки, растительность и
постройки; моделирует поселения, которые живут без игрока (профессии,
склад, цены от запаса, караваны, переселение, пересчёт за время
отсутствия); реализует бой, существ, задания, ремесло, торговлю и
развитие персонажа; выводит изображение собственным движком на Vulkan,
звук — процедурным синтезом; сохраняет мир с проверкой целостности.
Тип реализующей ЭВМ: смартфоны и планшеты на процессорах ARM64 с
поддержкой Vulkan 1.1; персональные компьютеры x86-64.
Язык: C++20, GLSL, Java.
ОС: Android 7.0 и выше; Linux.
Объём программы для ЭВМ: {kb} Кб (исходный текст).
Версия: коммит {commit[:12]} от {git('show', '-s', '--format=%cs', commit)}.
"""


def fodt(name, holder, author, commit, today):
    pages = []
    for rel, a, b in FRAGMENTS:
        lines = source_at(commit, SRC + '/' + rel).split('\n')
        b = min(b, len(lines))
        body = '\n'.join(
            f'<text:p text:style-name="Code">{escape(l.expandtabs(4)) or "<text:s/>"}</text:p>'
            for l in lines[a - 1:b])
        pages.append(
            f'<text:p text:style-name="Head">Фрагмент: app/src/main/cpp/{escape(rel)}, '
            f'строки {a}–{b} из {len(lines)}</text:p>\n{body}')
    fragments = '\n'.join(
        (f'<text:p text:style-name="Break"/>' if i else '') + p for i, p in enumerate(pages))
    title = f"""
<text:p text:style-name="TitleBig">Программа для ЭВМ</text:p>
<text:p text:style-name="TitleName">«{escape(name)}»</text:p>
<text:p text:style-name="Title">Депонируемые материалы: фрагменты исходного текста</text:p>
<text:p text:style-name="Title"><text:s/></text:p>
<text:p text:style-name="Title">Правообладатель: {escape(holder)}</text:p>
<text:p text:style-name="Title">Автор: {escape(author)}</text:p>
<text:p text:style-name="Title"><text:s/></text:p>
<text:p text:style-name="Title">Версия: коммит {commit}</text:p>
<text:p text:style-name="Title">{today}</text:p>"""
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<office:document xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0"
 xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0"
 xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0"
 xmlns:fo="urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0"
 office:version="1.3" office:mimetype="application/vnd.oasis.opendocument.text">
<office:font-face-decls>
 <style:font-face style:name="DejaVu Sans Mono" svg:font-family="'DejaVu Sans Mono'"
  xmlns:svg="urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0" style:font-pitch="fixed"/>
 <style:font-face style:name="DejaVu Sans" svg:font-family="'DejaVu Sans'"
  xmlns:svg="urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0"/>
</office:font-face-decls>
<office:styles>
 <style:style style:name="Code" style:family="paragraph">
  <style:paragraph-properties fo:margin-top="0cm" fo:margin-bottom="0cm" fo:line-height="100%"/>
  <style:text-properties style:font-name="DejaVu Sans Mono" fo:font-size="7.5pt"/>
 </style:style>
 <style:style style:name="Head" style:family="paragraph">
  <style:paragraph-properties fo:margin-bottom="0.2cm"/>
  <style:text-properties style:font-name="DejaVu Sans" fo:font-size="9pt" fo:font-weight="bold"/>
 </style:style>
 <style:style style:name="Title" style:family="paragraph">
  <style:paragraph-properties fo:text-align="center" fo:margin-bottom="0.3cm"/>
  <style:text-properties style:font-name="DejaVu Sans" fo:font-size="13pt"/>
 </style:style>
 <style:style style:name="TitleBig" style:family="paragraph" style:master-page-name="TitlePage">
  <style:paragraph-properties fo:text-align="center" fo:margin-top="4cm" fo:margin-bottom="0.5cm"/>
  <style:text-properties style:font-name="DejaVu Sans" fo:font-size="20pt" fo:font-weight="bold"/>
 </style:style>
 <style:style style:name="TitleName" style:family="paragraph">
  <style:paragraph-properties fo:text-align="center" fo:margin-bottom="1.5cm"/>
  <style:text-properties style:font-name="DejaVu Sans" fo:font-size="20pt" fo:font-weight="bold"/>
 </style:style>
 <style:style style:name="Footer" style:family="paragraph">
  <style:paragraph-properties fo:text-align="center"/>
  <style:text-properties style:font-name="DejaVu Sans" fo:font-size="9pt"/>
 </style:style>
</office:styles>
<office:automatic-styles>
 <style:page-layout style:name="A4">
  <style:page-layout-properties fo:page-width="21cm" fo:page-height="29.7cm"
   fo:margin-top="1.5cm" fo:margin-bottom="1cm" fo:margin-left="2cm" fo:margin-right="1.5cm"/>
  <style:footer-style><style:header-footer-properties fo:min-height="0.6cm"/></style:footer-style>
 </style:page-layout>
 <style:style style:name="Break" style:family="paragraph" style:master-page-name="Body">
  <style:paragraph-properties style:page-number="auto"/>
 </style:style>
</office:automatic-styles>
<office:master-styles>
 <style:master-page style:name="TitlePage" style:page-layout-name="A4" style:next-style-name="Body"/>
 <style:master-page style:name="Body" style:page-layout-name="A4">
  <style:footer><text:p text:style-name="Footer"><text:page-number text:select-page="current"/></text:p></style:footer>
 </style:master-page>
</office:master-styles>
<office:body><office:text>
{title}
<text:p text:style-name="Break"/>
{fragments}
</office:text></office:body>
</office:document>
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--holder', default='[ФИО правообладателя]')
    ap.add_argument('--author', default='[ФИО автора]')
    ap.add_argument('--name', default='Galdhold')
    ap.add_argument('--commit', default='HEAD')
    ap.add_argument('--out', default=os.path.join(PROJ, 'build', 'rospatent'))
    a = ap.parse_args()
    commit = git('rev-parse', a.commit)
    today = datetime.date.today().strftime('%d.%m.%Y')
    os.makedirs(a.out, exist_ok=True)
    text = referat(a.name, a.holder, a.author, commit)
    # Поле реферата в форме на Госуслугах принимает не больше 900 знаков.
    if len(text.strip()) > REFERAT_LIMIT:
        print(f'✗ реферат — {len(text.strip())} знаков, предел поля — {REFERAT_LIMIT}')
        return 1
    with open(os.path.join(a.out, 'referat.txt'), 'w', encoding='utf-8') as f:
        f.write(text)
    src = os.path.join(a.out, 'deposit.fodt')
    with open(src, 'w', encoding='utf-8') as f:
        f.write(fodt(a.name, a.holder, a.author, commit, today))
    filt = 'pdf:writer_pdf_Export:{"SelectPdfVersion":{"type":"long","value":"2"}}'
    subprocess.run(['soffice', '--headless', '--convert-to', filt, '--outdir', a.out, src],
                   check=True, capture_output=True)
    pdf = os.path.join(a.out, 'deposit.pdf')
    if not os.path.isfile(pdf):
        print('✗ PDF не собран'); return 1
    print(f'✓ {os.path.relpath(a.out, PROJ)}: referat.txt, deposit.pdf (PDF/A-2b)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
