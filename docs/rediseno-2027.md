# Sitio nuevo de OCRE Tecnologías: guía de trabajo

Estado: **preparación** (31 dic 2026). Sin código de diseño todavía.

## Alcance

OCRE decidió **empezar de cero**: no se reutilizan diseño, textos, estructura ni componentes del
sitio publicado. Solo se conserva la vía de despliegue (`DESPLIEGUE.md`). El sitio actual sigue en
línea hasta que OCRE apruebe el nuevo en pruebas.ocre.mx.

## Quién es OCRE

- Desde 2009, en Cancún, con cobertura nacional.
- Vende, instala y da servicio técnico a equipo para la industria gráfica: láser, CNC, plotters y
  robótica. En servicio también atiende impresión digital y acabados. **Por confirmar:** qué líneas
  se anuncian y cuál es el mensaje principal.
- Acción principal: WhatsApp 998 212 3429. Segundo teléfono: 998 989 9717.
- Sin clientes ni marcas en los textos por ahora. Las fotos propias son referencia, no se publican tal cual.

## Referencias del sector (revisadas el 31 dic 2026)

| Empresa | Qué tomar | Qué superar |
|---|---|---|
| Trotec (Austria) | Entrada por materiales y aplicaciones; ayuda y capacitación a la vista | Carrusel genérico |
| Kongsberg PCS | Asistente para elegir equipo; retos del cliente; soporte con sección propia | Logos repetidos |
| Zünd (Suiza) | Máquinas como objetos de estudio; casos con fecha y sector | Texto poco legible en el hero; servicio escondido |
| Bystronic (Suiza) | Tarjetas claras por familia | Servicio solo en el menú y el pie |
| TRUMPF (Alemania) | Entradas separadas por industria y aplicación | Avisos y carruseles antes del contenido |
| Hanwha Ocean (Corea) | Producto industrial en 3D contado con el desplazamiento | Es una marca de escala muy distinta |

Oportunidad: los fabricantes hablan de su propia máquina y dejan el servicio en segundo plano. OCRE
puede hablar del **taller completo del cliente** y de mantenerlo produciendo.

## Tecnología

| Pieza | Uso | Licencia |
|---|---|---|
| Next.js (exportación estática) | Compatible con el hosting | MIT |
| GSAP: ScrollTrigger, SplitText, DrawSVG, MorphSVG, Flip | Coreografía, logotipo y textos | Gratuita, incluso comercial |
| CSS scroll-driven animations y View Transitions | Efectos ligeros sin JavaScript | Estándar web |
| Lenis | Desplazamiento suave en escritorio | MIT |
| Three.js + React Three Fiber | Máquinas y escenas 3D | MIT |
| Blender (`bpy`) + ffmpeg | Videos cortos propios, sin créditos | GPL (solo la herramienta) |

Skills oficiales de GSAP en `.claude/skills/` (greensock/gsap-skills, MIT).

## SEO y AEO

- Una página por línea de equipo, por servicio y por necesidad del cliente; texto siempre en el HTML.
- Respuesta directa al inicio y preguntas reales de clientes con respuestas propias.
- JSON-LD que coincida con lo visible: LocalBusiness, Service, BreadcrumbList y VideoObject.
- Search Console y Perfil de Empresa de Google con los mismos datos que el sitio.
- `llms.txt` es opcional: Google indica que no influye en su Búsqueda.

## Límites de calidad

- LCP menor a 2.5 s, INP menor a 200 ms y CLS menor a 0.1 en celular.
- Texto e imagen fija de inmediato; el 3D y el video cargan después.
- Videos de 4 a 8 s, sin sonido, en AV1 y H.264, con imagen fija de respaldo.
- Completo sin animación para quien pide movimiento reducido o no tiene WebGL.
- Teclado, contraste AA y sin secuestrar el desplazamiento.

## Etapas

1. Respuestas de OCRE y dirección visual aprobada.
2. Logotipo y su SVG animado.
3. Portada y una línea de equipo, en escritorio y celular.
4. Resto de páginas y videos.
5. SEO, accesibilidad y rendimiento.
6. pruebas.ocre.mx, revisión de OCRE y publicación.
