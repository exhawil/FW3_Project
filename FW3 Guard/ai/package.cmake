# Part of the single Guard package. Count all files owned by the AI component group.
file(SIZE "${AI}" aiBytes)
math(EXPR installedBytes "${installedBytes} + ${aiBytes}")
foreach(asset ai/NOTICE.txt ai/host.json extension/manifest.json extension/popup.js
        extension/popup.html extension/popup.css extension/bridge.js extension/review.js
        extension/drag-free.js extension/icons/guard-16.png extension/icons/guard-32.png
        extension/icons/guard-48.png extension/icons/guard-128.png extension/rules/basic.json)
    file(SIZE "${SOURCE}/${asset}" bytes)
    math(EXPR installedBytes "${installedBytes} + ${bytes}")
endforeach()
