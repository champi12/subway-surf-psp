#!/bin/bash
# Arma dist/PSP/GAME/SUBWAY con el EBOOT y (si existe) la carpeta data/ generada con tools/extract.py
#   ./build_dist.sh            version publica (sin devlog)
#   DEVLOG=1 ./build_dist.sh   version de pruebas: devlog.txt, rastreo de tirones y capturador de cuelgues (crash.txt)
#   NOANALOG=1 ./build_dist.sh sin el stick analogico (para consolas con el stick estropeado); se puede juntar con DEVLOG
#   DEDUPE=0 ./build_dist.sh   sin juntar lo repetido entre mapas (data/ ocupa el doble o mas)
set -e
cd "$(dirname "$0")"
DEVLOG=${DEVLOG:-0}
NOANALOG=${NOANALOG:-0}
# siempre desde cero: con objetos viejos, un .c sin cambios no se recompila aunque cambie un .h que usa
# (paso con NodeRT en scene.h: anim.o se quedo con la estructura antigua y la camara y los personajes salian rotos)
make clean > /dev/null
make -C exhandler clean > /dev/null 2>&1 || true
make -C exhandler/loader clean > /dev/null 2>&1 || true
make -C relaunch clean > /dev/null 2>&1 || true
make DEVLOG=$DEVLOG NOANALOG=$NOANALOG WORLD15=${WORLD15:-1} WORLD16=${WORLD16:-0} WORLD17=${WORLD17:-0} WORLD18=${WORLD18:-0} WORLD19=${WORLD19:-0} WORLD110=${WORLD110:-0} WORLD111=${WORLD111:-0} WORLD112=${WORLD112:-0} WORLD113=${WORLD113:-0}
rm -rf dist
mkdir -p dist/PSP/GAME/SUBWAY
cp EBOOT.PBP dist/PSP/GAME/SUBWAY/
# selector de mapas: relaunch.prx vuelve a lanzar el juego al cambiar de mapa (desde kernel; si el CFW no deja cargar
# modulos de kernel desde un juego, con exloader.prx y kubridge). Van en todas las versiones
make -C relaunch
make -C exhandler/loader
cp relaunch/relaunch.prx exhandler/loader/exloader.prx dist/PSP/GAME/SUBWAY/
if [ "$DEVLOG" != 0 ]; then
    make -C exhandler      # capturador de excepciones (crash.txt)
    cp exhandler/exhandler.prx dist/PSP/GAME/SUBWAY/
    cp subway.elf dist/subway.elf   # para traducir crash.txt a funcion y linea (tools/crash.sh); no va a la PSP
fi
if [ -d data ]; then
    cp -rL data dist/PSP/GAME/SUBWAY/   # -L: si data es un enlace, se copia lo que hay dentro
    rm -rf dist/PSP/GAME/SUBWAY/data/{wav,meshes.txt,.version,ICON0.PNG,PIC1.PNG} dist/PSP/GAME/SUBWAY/data/w15/meshes.txt
    # lo que es igual en varios mapas (personajes, tablas, interfaz...) una sola vez: data/pool_tex.bin,
    # data/pool_mesh.bin y .ref (ver tools/dedupe.py). Solo en la copia: data/ no cambia. DEDUPE=0 lo deja como antes
    if [ "${DEDUPE:-1}" != 0 ]; then
        echo "Quitando lo repetido entre mapas..."
        python3 tools/dedupe.py dist/PSP/GAME/SUBWAY/data
    fi
fi
[ "$DEVLOG" != 0 ] && echo "Version de PRUEBAS (con devlog)" || echo "Version publica (sin devlog)"
[ "$NOANALOG" != 0 ] && echo "Stick analogico DESACTIVADO (NOANALOG=1)"
echo "Listo: dist/PSP/GAME/SUBWAY (copiala a la Memory Stick en ms0:/PSP/GAME/)"
