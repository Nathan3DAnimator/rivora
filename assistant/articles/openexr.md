id: openexr
kind: howto
title: Abrir OpenEXR (.exr) | Open OpenEXR (.exr) files | Abrir OpenEXR (.exr)
keys: exr, openexr, .exr, hdr, hdri, imagem hdr, hdr image, float, half, 16 bits, 32 bits, piz, zip, zips, rle, dwaa, dwab, exr nao abre, exr won't open, exr no abre, ceu hdri, sky hdri, render passes, blender exr, substance exr
--- pt
```diagram steps
Arraste o .exr para o Content Browser | Duplo clique: o visualizador com Exposição | Use num Image Texture
```
## O que abre
- Arquivos **OpenEXR de linhas** (o padrão do Blender, Substance, Houdini, Nuke e Photoshop), canais **half** (16 bits) ou **float** (32 bits), com as compressões **ZIP**, **ZIPS**, **RLE** ou **nenhuma**.
- Os canais **R, G, B** (e **A**); numa camada com nome (`diffuse.R`) a parte final; um **Y** sozinho vira cinza.
- No visualizador de textura a imagem guarda os valores acima de 1: o controle **Exposição HDR** clareia ou escurece para ver luzes e sombras. O material lê a imagem em 0 EV, como um `.hdr`.

## O que não abre (e o aviso diz)
- **PIZ, PXR24, B44, DWAA, DWAB**: salve de novo com **ZIP** (no Blender: Saída > Codec ZIP). Os HDRIs que vêm com o Blender usam DWAB.
- Arquivos em **tiles**, **deep** ou de **várias partes**: salve uma camada em linhas.
--- en
```diagram steps
Drag the .exr into the Content Browser | Double-click: the viewer with Exposure | Use it in an Image Texture
```
## What opens
- **Scanline OpenEXR** files (Blender's, Substance's, Houdini's, Nuke's and Photoshop's default), **half** (16-bit) or **float** (32-bit) channels, compressed with **ZIP**, **ZIPS**, **RLE** or **none**.
- The **R, G, B** (and **A**) channels; in a named layer (`diffuse.R`) its last part; a lone **Y** becomes gray.
- In the texture viewer the picture keeps its values above 1: the **HDR Exposure** slider brightens or darkens it to see the lights and the shadows. A material reads it at 0 EV, as a `.hdr`.

## What doesn't (and the window says why)
- **PIZ, PXR24, B44, DWAA, DWAB**: save it again with **ZIP** (in Blender: Output > Codec ZIP). The HDRIs Blender ships use DWAB.
- **Tiled**, **deep** or **multi-part** files: save one layer as scanlines.
--- es
```diagram steps
Arrastra el .exr al Explorador de contenidos | Doble clic: el visor con Exposición | Úsalo en un Image Texture
```
## Qué abre
- Archivos **OpenEXR por líneas** (el formato por defecto de Blender, Substance, Houdini, Nuke y Photoshop), canales **half** (16 bits) o **float** (32 bits), con compresión **ZIP**, **ZIPS**, **RLE** o **ninguna**.
- Los canales **R, G, B** (y **A**); en una capa con nombre (`diffuse.R`) su parte final; una **Y** sola se vuelve gris.
- En el visor de texturas la imagen conserva los valores por encima de 1: el control **HDR Exposure** aclara u oscurece para ver luces y sombras. Un material la lee a 0 EV, como un `.hdr`.

## Qué no abre (y el aviso lo dice)
- **PIZ, PXR24, B44, DWAA, DWAB**: guárdalo de nuevo con **ZIP** (en Blender: Salida > Códec ZIP). Los HDRI que trae Blender usan DWAB.
- Archivos en **tiles**, **deep** o de **varias partes**: guarda una capa por líneas.
