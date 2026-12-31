# Rediseño de ocre.mx: guía de trabajo

Estado: **preparación** (31 dic 2026). Aún no hay código nuevo en esta rama. Nada se publica en
ocre.mx hasta que OCRE apruebe la vista en pruebas.ocre.mx.

## Decisiones confirmadas por OCRE

- Ubicación Cancún (no Mérida), desde 2009, cobertura nacional.
- Acción principal: escribir por WhatsApp al 998 212 3429. Segundo teléfono: 998 989 9717.
- Estilo cinematográfico, con animación en interacciones y desplazamiento, y videos cortos.
- Se conserva el símbolo hexagonal (`components/Simbolo.tsx`) y se anima en SVG.
- Se agregan Proyectos y Preguntas frecuentes. Se quita la sección OCRE OS; queda el botón de acceso.
- Sin clientes ni marcas en los textos. Las fotos propias sirven de referencia, no se publican tal cual.
- El hosting es estático: todo se compila antes de subir (ver `DESPLIEGUE.md`).

## Concepto propuesto (por aprobar): «Un solo trazo»

El logotipo ya es una ruta de corte: perforación, entrada y contorno. Esa línea no termina en el
hero: sigue cortando hacia abajo por toda la página, dibuja cada máquina, une los pasos del servicio
y al final cierra el hexágono sobre el botón de WhatsApp.

- Cada línea de equipo es un material: acero, madera, óxido, MDF, vinil y pieza robotizada.
- Momento interactivo: en Limpieza láser, el visitante retira el óxido con el cursor o el dedo.
- Una sola idea fuerte y mucho espacio alrededor, en lugar de un efecto distinto por sección.

## Logotipo animado: entregables

1. Entrada completa (unos 3 s): perforación, corte, enfriado, letras y «TECNOLOGÍAS».
2. Versión corta para el encabezado y transición entre páginas.
3. Indicador de carga y respuesta al cursor.
4. SVG autónomo (CSS dentro del archivo, sin librerías) y versión fija para impresión y bordado.

## Tecnología

| Pieza | Uso | Licencia |
|---|---|---|
| Next.js (exportación estática) | Base actual del sitio | MIT |
| GSAP + ScrollTrigger, SplitText, DrawSVG, MorphSVG, Flip | Coreografía, trazo del logo, textos | Gratuita, incluso comercial |
| CSS scroll-driven animations y View Transitions | Efectos ligeros sin JavaScript | Estándar web |
| Lenis | Desplazamiento suave en escritorio | MIT |
| Three.js + React Three Fiber | Hero 3D: placa, haz, chispas | MIT |
| Blender (`bpy`) + ffmpeg | Videos cortos propios, sin créditos | GPL (solo la herramienta) |

Las skills oficiales de GSAP están en `.claude/skills/` (greensock/gsap-skills, MIT).

## SEO y AEO

- Una página por línea de equipo y una de servicio técnico, además de la portada: hoy todo vive en
  una sola URL y no puede posicionar por equipo.
- Todo el texto en el HTML, nunca solo dentro de un lienzo o un video. Un H1 por página.
- Respuesta directa al inicio de cada página, y preguntas reales de clientes con respuestas propias.
- JSON-LD que coincida con lo visible: LocalBusiness, Service, BreadcrumbList y VideoObject.
- `sitemap.xml`, `robots.txt`, canónicas e imagen para compartir por página.
- Search Console y Perfil de Empresa de Google con los mismos datos que el sitio.
- `llms.txt` es opcional: Google indica que no influye en su Búsqueda.

## Límites de calidad

- LCP menor a 2.5 s, INP menor a 200 ms y CLS menor a 0.1 en celular.
- El hero muestra texto e imagen fija de inmediato; el 3D y el video cargan después.
- Videos de 4 a 8 s, sin sonido, en AV1 y H.264, con imagen fija de respaldo.
- Con movimiento reducido, celular limitado o sin WebGL, el sitio se ve completo y sin animación pesada.
- Navegación por teclado, contraste AA y sin secuestrar el desplazamiento.

## Etapas

1. Aprobación de dirección visual: hero y una línea de equipo, en escritorio y celular.
2. Logotipo animado.
3. Resto de páginas y videos.
4. SEO, accesibilidad y rendimiento.
5. pruebas.ocre.mx, revisión de OCRE y publicación.
