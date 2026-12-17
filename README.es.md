<img src="doc/logo.png" align="right" height="90" />

# rAthena
![clang](https://img.shields.io/github/actions/workflow/status/rathena/rathena/build_servers_clang.yml?label=clang%20build&logo=llvm) 
![cmake](https://img.shields.io/github/actions/workflow/status/rathena/rathena/build_servers_cmake.yml?label=cmake%20build&logo=cmake)
![gcc](https://img.shields.io/github/actions/workflow/status/rathena/rathena/build_servers_gcc.yml?label=gcc%20build&logo=gnu) 
![ms](https://img.shields.io/github/actions/workflow/status/rathena/rathena/build_servers_msbuild.yml?label=ms%20build&logo=visualstudio) 
![GitHub](https://img.shields.io/github/license/rathena/rathena.svg) 
![commit activity](https://img.shields.io/github/commit-activity/w/rathena/rathena) 
![GitHub repo size](https://img.shields.io/github/repo-size/rathena/rathena.svg)
[![Ask DeepWiki](https://deepwiki.com/badge.svg)](https://deepwiki.com/rathena/rathena)

[English](README.md) · **Español**

> rAthena es un proyecto colaborativo de desarrollo de software dedicado a crear un paquete de servidor robusto para juegos de rol multijugador masivos en línea (MMORPG). Está escrito en C++ y es muy versátil: incluye NPC, warps y modificaciones. Lo administra en conjunto un grupo de voluntarios de todo el mundo, junto con una enorme comunidad que aporta pruebas de calidad y soporte. rAthena es la continuación del proyecto eAthena.

[Foro](https://rathena.org/board)|[Discord](https://rathena.org/discord)|[Wiki](https://github.com/rathena/rathena/wiki)|[FluxCP](https://github.com/rathena/FluxCP)|[Financiamiento colectivo](https://rathena.org/board/crowdfunding/)|[Preguntas sobre forks y pull requests](https://rathena.org/board/topic/86913-pull-request-qa/)
--------|--------|--------|--------|--------|--------

### Índice
1. [Requisitos previos](#1-requisitos-previos)
2. [Instalación](#2-instalación)
3. [Solución de problemas](#3-solución-de-problemas)
4. [Más documentación](#4-más-documentación)
5. [Cómo contribuir](#5-cómo-contribuir)
6. [Licencia](#6-licencia)

## 1. Requisitos previos
Antes de instalar rAthena necesitas algunas herramientas y aplicaciones, que cambian
según el sistema operativo que uses.

### Hardware
Tipo de hardware | Mínimo | Recomendado
------|------|------
CPU | 1 núcleo | 2 núcleos
RAM | 1 GB | 2 GB
Espacio en disco | 300 MB | 500 MB

### Sistema operativo y compilador recomendado
Sistema operativo | Compilador
------|------
Linux  | [gcc-6 o más reciente](https://www.gnu.org/software/gcc/gcc-6/) / [Make](https://www.gnu.org/software/make/)
Windows | [MS Visual Studio 2017 o más reciente](https://www.visualstudio.com/downloads/)

### Aplicaciones necesarias
Aplicación | Nombre
------|------
Base de datos | [MySQL 5 o más reciente](https://www.mysql.com/downloads/) / [MariaDB 5 o más reciente](https://downloads.mariadb.org/)
Git | [Windows](https://gitforwindows.org/) / [Linux](https://git-scm.com/download/linux)

### Aplicaciones opcionales
Aplicación | Nombre
------|------
Base de datos | [MySQL Workbench 5 o más reciente](http://www.mysql.com/downloads/workbench/)

## 2. Instalación

### Instrucciones completas de instalación (en inglés)
  * [Windows](https://github.com/rathena/rathena/wiki/Install-on-Windows)
  * [CentOS](https://github.com/rathena/rathena/wiki/Install-on-Centos)
  * [Debian](https://github.com/rathena/rathena/wiki/Install-on-Debian)
  * [FreeBSD](https://github.com/rathena/rathena/wiki/Install-on-FreeBSD)

## 3. Solución de problemas

Si tienes problemas para iniciar tu servidor, lo primero es revisar qué está pasando
en las consolas. La mayoría de las veces, los problemas se resuelven con solo leer los
mensajes de error. Si necesitas más ayuda, consulta la [wiki](https://github.com/rathena/rathena/wiki)
o los [foros](https://rathena.org/board).

## 4. Más documentación
rAthena incluye una gran colección de archivos de ayuda y scripts de NPC de ejemplo en el
directorio /doc/. Ahí hay explicaciones detalladas de los comandos de script de NPC, los
atcommands (@), los permisos de grupo, los bonus de ítems y las estructuras de paquetes,
entre muchos otros temas. Recomendamos a todos los usuarios revisar ese directorio antes
de pedir ayuda en otro lado.

## 5. Cómo contribuir
Los detalles para contribuir con rAthena están en [CONTRIBUTING.md](https://github.com/rathena/rathena/blob/master/.github/CONTRIBUTING.md) (en inglés).

## 6. Licencia
Copyright (c) rAthena Development Team. Distribuido bajo la [GNU General Public License v3.0](https://github.com/rathena/rathena/blob/master/LICENSE).

> Esta es una traducción del [README original en inglés](README.md). Si hay diferencias, vale la versión en inglés.
