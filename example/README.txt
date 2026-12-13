Ext4Lab — пример работы
=======================

Что в папке
-----------
  demo.ext4        небольшой образ ext4 (8 МиБ) с готовым деревом файлов
  run-example.cmd  пошаговая демонстрация команд Ext4Lab
  README.txt       это описание


Что внутри demo.ext4
--------------------
  /hello.txt            17 байт
  /big.bin              200 000 байт (49 блоков одним extent)
  /frag.bin             файл из двух extent-ов, 12 288 байт
  /docs/                каталог
  /docs/readme.md       текстовый файл
  /docs/sub/            вложенный каталог
  /docs/sub/deep.txt    текстовый файл
  /link                 символическая ссылка на /hello.txt
  /empty/               пустой каталог
  /bigdir/              индексированный каталог (dir_index)
  /bigdir/f0..f3        четыре файла

Образ создан с metadata_csum, 64bit, extents, flex_bg, dir_index —
то есть так же, как современный mkfs.ext4, и проверен независимым
валидатором.


Требования
----------
  Windows 10/11 (x64 или x86).
  Программа берётся из соседней папки ext4lab\dist:
  ext4lab.exe (x64) или ext4lab-x86.exe (x86).
  Права администратора не нужны: работа идёт с файлом-образом.


Как запустить
-------------
  Двойной щелчок по run-example.cmd.
  Либо из консоли:

      cd ext4lab\example
      run-example.cmd


Что покажет сценарий
--------------------
  [1]  info    — параметры файловой системы
  [2]  ls -l   — список корня с правами, размерами и inode
  [3]  tree    — дерево каталогов
  [4]  копия demo.ext4 в _work\work.img (оригинал не меняется)
  [5]  get -r  — извлечение каталога /docs на диск
  [6]  rm -r   — удаление /docs со всем содержимым, затем дерево
  [7]  rm -r   — удаление индексированного /bigdir
  [8]  check   — проверка согласованности после удалений
  [9]  sparsify — упаковка в sparse и просмотр результата
  [10] rm по sparse — ожидаемый отказ (sparse только для чтения)

Все результаты складываются в example\_work; папку можно удалить
и запустить сценарий заново.


То же самое вручную
-------------------
  ext4lab info  demo.ext4
  ext4lab ls    demo.ext4 / -l
  ext4lab tree  demo.ext4 /

  copy demo.ext4 work.img
  ext4lab get   work.img /docs C:\temp\docs -r
  ext4lab rm    work.img /docs -r
  ext4lab rm    work.img /bigdir -r
  ext4lab check work.img

  ext4lab sparsify work.img work.sparse.img
  ext4lab info     work.sparse.img


Важно
-----
  * demo.ext4 в сценарии не изменяется: все правки идут по копии.
  * Удаление из sparse-образа запрещено: сначала unsparse, потом rm,
    затем sparsify.
  * Размер образа после удаления файлов не уменьшается: ext4 не
    обнуляет освобождённые блоки. Для уменьшения нужен zerofree.
  * После правок полезно дополнительно прогнать e2fsck -f на Linux.

Подробная справка — в ext4lab\dist\ext4lab-ru.chm.
