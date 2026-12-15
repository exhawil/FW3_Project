#pragma once

namespace fw3::ui {

enum class ToolIcon {
    folder, tree, refresh, explorer, hierarchy, settings, files, filter, preview,
    extract, archive, extractSelection, up, columns, previous, next, zoomIn, zoomOut, theme, save, wrap, highlight,
    search, close, matchCase, edit, remove, restore, stop, tiles, history, hide,
    play, pause, fullscreen, newFile, redo, brush, eraser, marquee, palette, strokeWidth, picture, terminal,
    ellipseSelect, lasso, wand, eyedropper, selectionOptions, layerAdd, layerMerge, down, movePixels, visible,
    dimensionWidth, dimensionHeight, opacity, dockPanel, textTool, shapeTool,
    fillBucket, gradient, collapsePane, expandPane, grid, objectPointer,
    pageSingle, pageFacing, fitPage, actualSize, continuousPages, apply, saveAs, imageInsert, layerLock, annotationArrow, crop,
    polygonLasso, cloneStamp, clipboard, scissors, imageResize, canvasResize, rotateRight, rotateLeft,
    angleGuide, flipHorizontal, flipVertical, toneCurve, histogram, exposure, temperature, tonalSplit,
    sparkles, blur, sharpen, exportFile, layerMask, alignObjects, maskInvert, rasterize,
    textBold, textItalic, textUnderline, textStrikethrough, none, volume, volumeMuted, subtitles, playlist, exitFullscreen,
    mailReply, mailForward, add, mailSend, mailInbox, mailDraft, mailRead, mailUnread, mailFlag, mailAccount, database, clock, addressBook,
    textAlignLeft, textAlignCenter, textAlignRight, horizontalRule, unicodeSymbol, bulletList, numberedList, hyperlink,
    indentDecrease, indentIncrease, lineSpacing, chevronDown, mailReplyAll, textSuperscript, textSubscript,
    forwardFive, backFive, shield, network, minimize,
    shapeLine, shapeTriangle, shapeSquare, shapeCircle,
    home, person, star, heart, pin, download, upload, bell, help, info, lock, unlock, menu, more, externalLink,
    groupObjects, ungroupObjects, outlineWidth, elbowArrow, processor, memory, graphicsCard, microphone, recordOutput, splitClip, motionFrames, solo, warning, count
};

} // namespace fw3::ui
