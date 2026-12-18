// Indices belong to the editor model. Visual order belongs to the rack.
const BRUSH_META = [
  { name: '圆笔',   label: '圆头笔', darkInk: '#8995FA', lightInk: '#5663CF' },
  { name: '马克笔', darkInk: '#E6B355', lightInk: '#C88B28' },
  { name: '钢笔',   darkInk: '#E8ECF4', lightInk: '#202430' },
  { name: '铅笔',   darkInk: '#AAB6CB', lightInk: '#475167' },
  { name: '粉笔',   darkInk: '#83BE9A', lightInk: '#398159' },
  { name: '蜡笔',   darkInk: '#DF7D78', lightInk: '#BE5650' },
  { name: '水彩笔', darkInk: '#5AB3CA', lightInk: '#237E99' },
  { name: '激光笔', darkInk: '#F35C61', lightInk: '#D53D46' },
  { name: '橡皮',   label: '橡皮擦', darkInk: '#B8C1D5', lightInk: '#707B93' }
];
const RACK_ORDER = [0, 1, 2, 5, 4, 3, 6, 7];
const ERASER_SETTINGS_ICON = `
  <svg class="hd-eraser-icon" width="26" height="26" viewBox="0 0 26 26"
       fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" aria-hidden="true">
    <circle cx="13" cy="13" r="11.5"/>
    <path d="M9 9L17 17M17 9L9 17"/>
  </svg>`;

// All working tips start near y=7. The dock masks the tail, never the tip.
// Keep the artwork 1:1 — changes in the size of the hit target must not resize it.
function physicalToolSVG(index) {
  const E = 'stroke="var(--p-edge)" stroke-width=".95" stroke-linejoin="round" stroke-linecap="round"';
  const svg = art => `<svg class="hd-pen-svg" viewBox="0 0 48 96" fill="none" aria-hidden="true">${art}</svg>`;
  switch (index) {
    case 0: // 圆头笔 C · 圆毡头与连续弧肩
      return svg(`
        <path d="M20.2 18.8L20.8 11.4C21 8.8 22.2 7.4 24 7.4C25.8 7.4 27 8.8 27.2 11.4L27.8 18.8H20.2Z" fill="var(--pen-ink)"/>
        <path d="M25.2 7.9C26.4 8.6 27 9.8 27.2 11.4L27.8 18.8H25.3L25.2 7.9Z" fill="#000000" opacity="0.18"/>
        <path d="M19.4 18.8H28.6L29.4 22.6H18.6L19.4 18.8Z" fill="var(--p-metal)"/>
        <path d="M26.5 18.8H28.6L29.4 22.6H27L26.5 18.8Z" fill="var(--p-metal-sh)"/>
        <path d="M18.6 22.6H29.4C30.9 28.0 33 32.8 34 38.6V96H14V38.6C15 32.8 17.1 28.0 18.6 22.6Z" fill="var(--p-body)"/>
        <path d="M16.3 38.6C17.1 32.8 18.8 28.0 19.9 22.6H21.9C20.9 28.0 19.6 32.8 18.8 38.6V96H16.3V38.6Z" fill="var(--p-body-hi)"/>
        <path d="M29.4 22.6C30.9 28.0 33 32.8 34 38.6V96H29.9V38.6C29.2 32.8 28.1 28.0 27.3 22.6H29.4Z" fill="var(--p-body-sh)"/>
        <rect x="14" y="40.2" width="20" height="5.0" fill="var(--pen-ink)"/>
        <rect x="16.3" y="40.2" width="2.5" height="5.0" fill="#ffffff" opacity="0.16"/>
        <rect x="29.9" y="40.2" width="4.1" height="5.0" fill="#000000" opacity="0.18"/>
        <path d="M18.6 22.6H29.4C30.9 28.0 33 32.8 34 38.6V96H14V38.6C15 32.8 17.1 28.0 18.6 22.6Z" fill="none" ${E}/>
        <line x1="14.3" y1="38.2" x2="33.7" y2="38.2" stroke="var(--p-seam)" stroke-width="0.95"/>`);
    case 1: // 马克笔 · 斜切面
      return svg(`
        <path d="M17.2 14.8L28.9 7.8C29.6 7.3 30.4 7.9 30.4 8.9V21.5H17.2V14.8Z" fill="var(--pen-ink)"/>
        <path d="M17.2 14.8L28.9 7.8C29.6 7.3 30.4 7.9 30.4 8.9V11.6L17.2 18.4V14.8Z" fill="#ffffff" opacity="0.22"/>
        <path d="M27 9.0L30.4 8.2V21.5H27V9.0Z" fill="#000000" opacity="0.16"/>
        <path d="M16.7 21.5H31.3L35 32.8V96H13V32.8L16.7 21.5Z" fill="var(--p-body)"/>
        <path d="M15.5 32.8L18.3 21.5H20.7L18.3 32.8V96H15.5V32.8Z" fill="var(--p-body-hi)"/>
        <path d="M31.3 21.5L35 32.8V96H30.5V32.8L28.8 21.5H31.3Z" fill="var(--p-body-sh)"/>
        <rect x="13" y="37.0" width="22" height="5.8" fill="var(--pen-ink)"/>
        <rect x="15.5" y="37.0" width="2.8" height="5.8" fill="#ffffff" opacity="0.16"/>
        <rect x="30.5" y="37.0" width="4.5" height="5.8" fill="#000000" opacity="0.18"/>
        <line x1="24" y1="49.5" x2="24" y2="68.0" stroke="var(--p-seam)" stroke-width="1.15" stroke-linecap="round"/>
        <path d="M16.7 21.5H31.3L35 32.8V96H13V32.8L16.7 21.5Z" fill="none" ${E}/>
        <line x1="13.3" y1="32.8" x2="34.7" y2="32.8" stroke="var(--p-seam)" stroke-width="1"/>`);
    case 2: // 钢笔 · 铂色笔尖与黄铜环
      return svg(`
        <path d="M24 6.2L30.8 20.6L28.5 31.8H19.5L17.2 20.6L24 6.2Z" fill="var(--p-metal-hi)"/>
        <path d="M24 6.2L30.8 20.6L28.5 31.8H24V6.2Z" fill="var(--p-metal)"/>
        <path d="M27.8 14.4L30.8 20.6L28.5 31.8H26.8L27.8 14.4Z" fill="var(--p-metal-sh)"/>
        <line x1="24" y1="7.4" x2="24" y2="20.4" stroke="#181c26" stroke-width="1.1" stroke-linecap="round"/>
        <circle cx="24" cy="21.5" r="1.65" fill="var(--pen-ink)" stroke="#181c26" stroke-width="0.8"/>
        <path d="M18.2 31.8H29.8L33.4 42.2V96H14.6V42.2L18.2 31.8Z" fill="var(--p-dark)"/>
        <path d="M16.9 42.2L19.6 31.8H21.7L19.5 42.2V96H16.9V42.2Z" fill="var(--p-dark-hi)"/>
        <path d="M29.8 31.8L33.4 42.2V96H29.5V42.2L27.6 31.8H29.8Z" fill="var(--p-dark-sh)"/>
        <rect x="14.6" y="42.0" width="18.8" height="2.4" fill="var(--p-trim)"/>
        <rect x="14.6" y="44.4" width="18.8" height="3.6" fill="var(--pen-ink)"/>
        <rect x="29.5" y="44.4" width="3.9" height="3.6" fill="#000000" opacity="0.20"/>
        <path d="M18.2 31.8H29.8L33.4 42.2V96H14.6V42.2L18.2 31.8Z" fill="none" ${E}/>`);
    case 6: // 水彩笔 · 偏锋聚尖、双压线金属箍
      return svg(`
        <path d="M25.7 6.4C25.5 11 31.3 15.1 31.3 22.7C31.3 25.3 30.3 27.3 29.4 28.8H18.5C17.2 27 16.5 25.3 16.5 22.3C16.5 15.7 23 12.5 25.7 6.4Z" fill="var(--pen-ink)"/>
        <path d="M25.7 6.4C25.5 11 31.3 15.1 31.3 22.7C31.3 25.3 30.3 27.3 29.4 28.8H24.7C29.1 20.2 24.3 12.8 25.7 6.4Z" fill="#122438" opacity=".32"/>
        <path d="M24 11.3C20.6 18.2 20.4 20.5 20.9 26.8Q14.6 21 24 11.3Z" fill="#fff" opacity=".21"/>
        <path d="M17.6 27.6H30.4L32.8 42H15.2Z" fill="var(--p-metal)"/>
        <path d="M19.1 27.6H21.4L20.5 42H17.5Z" fill="var(--p-metal-hi)"/>
        <path d="M27.4 27.6H30.4L32.8 42H28.5Z" fill="var(--p-metal-sh)"/>
        <path d="M17.4 30H30.6M16.1 38.6H31.9" stroke="var(--p-seam)" stroke-width="1.2"/>
        <path d="M15 42H33L33.8 96H14.2Z" fill="var(--p-body)"/>
        <path d="M17 42H19.5L19.1 96H16.5Z" fill="var(--p-body-hi)"/>
        <path d="M29.1 42H33L33.8 96H29.6Z" fill="var(--p-body-sh)"/>
        <path d="M15 44.3H33V49H15Z" fill="var(--pen-ink)"/>
        <path d="M29.1 44.3H33V49H29.1Z" fill="#000" opacity=".18"/>
        <path d="M15 42H33L33.8 96H14.2Z" ${E}/>`);
    case 3: // 铅笔 · 石墨尖、三面木纹与六角漆杆
      return svg(`
        <path d="M23.6 7.2Q24 6.2 24.4 7.2L32.5 34.7V39H15.5V34.7Z" fill="var(--p-wood)"/>
        <path d="M24.4 9L32.5 34.7V38H27.9L24.8 13Z" fill="var(--p-wood-sh)"/>
        <path d="M15.5 34.7L22.9 10L20 35.6H15.5Z" fill="#fff" opacity=".28"/>
        <path d="M23.5 7.4Q24 6 24.5 7.4L26.7 15Q24 13.7 21.3 15Z" fill="var(--pen-ink)"/>
        <path d="M15.5 34.7Q17.5 30 19.9 34.8Q24 29.8 28.1 34.8Q30.5 30 32.5 34.7V96H15.5Z" fill="var(--p-body)"/>
        <path d="M15.5 34.7Q17.5 30 19.9 34.8V96H15.5Z" fill="var(--p-body-hi)"/>
        <path d="M28.1 34.8Q30.5 30 32.5 34.7V96H28.1Z" fill="var(--p-body-sh)"/>
        <path d="M15.5 38.6H32.5V42.4H15.5Z" fill="var(--pen-ink)"/>
        <path d="M15.5 38.6H19.9V42.4H15.5Z" fill="#fff" opacity=".24"/>
        <path d="M28.1 38.6H32.5V42.4H28.1Z" fill="#000" opacity=".2"/>
        <path d="M15.5 34.7Q17.5 30 19.9 34.8Q24 29.8 28.1 34.8Q30.5 30 32.5 34.7V96H15.5Z" ${E}/>`);
    case 4: // 粉笔 · 磨斜平顶粉笔柱与保护笔套
      return svg(`
        <path d="M16.3 12.2C16.3 10.6 17.2 9.8 18.8 9.3L28.8 7.7C30.6 7.4 31.7 8.3 31.7 10.0V32.2H16.3V12.2Z" fill="var(--pen-ink)"/>
        <path d="M16.3 12.0C16.3 10.5 17.4 9.7 19 9.3L28.8 7.7C30.5 7.4 31.7 8.3 31.7 9.8C31.7 11.2 30.3 12.0 28.4 12.4L19.3 13.8C17.5 14.1 16.3 13.4 16.3 12.0Z" fill="#ffffff" opacity="0.38"/>
        <path d="M16.6 12.6C17.7 13.7 19.3 13.9 21.3 13.5L28.5 12.3C30.2 12.0 31.3 11.2 31.7 10.1" stroke="#ffffff" stroke-width="0.85" opacity="0.34" stroke-linecap="round"/>
        <path d="M17.9 13.7L20.3 13.3V32.2H17.9V13.7Z" fill="#ffffff" opacity="0.19"/>
        <path d="M27.7 12.2L31.7 10.4V32.2H27.7V12.2Z" fill="#000000" opacity="0.17"/>
        <circle cx="21.9" cy="18.8" r="0.85" fill="#ffffff" opacity="0.34"/>
        <circle cx="25.5" cy="24.5" r="0.7" fill="#ffffff" opacity="0.26"/>
        <circle cx="22.1" cy="27.2" r="0.65" fill="#000000" opacity="0.14"/>
        <rect x="16.3" y="30.2" width="15.4" height="2.0" fill="#000000" opacity="0.14"/>
        <path d="M15.6 31.8H32.4L33.2 34.0V96H14.8V34.0L15.6 31.8Z" fill="var(--p-body)"/>
        <path d="M16.9 34.0L17.5 31.8H19.6L19.2 34.0V96H16.9V34.0Z" fill="var(--p-body-hi)"/>
        <path d="M29 31.8H32.4L33.2 34.0V96H29.5V34.0L29 31.8Z" fill="var(--p-body-sh)"/>
        <rect x="14.8" y="38.6" width="18.4" height="5.0" fill="var(--pen-ink)"/>
        <rect x="16.9" y="38.6" width="2.3" height="5.0" fill="#ffffff" opacity="0.18"/>
        <rect x="29.5" y="38.6" width="3.7" height="5.0" fill="#000000" opacity="0.18"/>
        <line x1="15.1" y1="34.2" x2="32.9" y2="34.2" stroke="var(--p-seam)" stroke-width="0.95"/>
        <line x1="15.3" y1="47.2" x2="32.7" y2="47.2" stroke="var(--p-seam)" stroke-width="0.9"/>
        <path d="M20.4 53.5H27.6M20.4 57.0H27.6M20.4 60.5H27.6" stroke="var(--p-seam)" stroke-width="1.0" stroke-linecap="round"/>
        <path d="M15.6 31.8H32.4L33.2 34.0V96H14.8V34.0L15.6 31.8Z" fill="none" ${E}/>`);
    case 5: // 蜡笔 · 钝锥蜡芯、露肩蜡颈与波浪纸衣
      return svg(`
        <path d="M15.9 32.0V24.4L20.2 9.2C20.5 8.1 21.2 7.6 22.2 7.6H25.8C26.8 7.6 27.5 8.1 27.8 9.2L32.1 24.4V32.0H15.9Z" fill="var(--pen-ink)"/>
        <path d="M21.2 8.2C21.5 7.7 21.9 7.6 22.3 7.6H25.7C26.1 7.6 26.5 7.7 26.8 8.2C26.2 8.9 25.2 9.1 24 9.1C22.8 9.1 21.8 8.9 21.2 8.2Z" fill="#ffffff" opacity="0.28"/>
        <path d="M17.9 24.4L21.4 8.4H22.8L20 24.4V32.0H17.9V24.4Z" fill="#ffffff" opacity="0.24"/>
        <path d="M25.8 7.6C26.8 7.6 27.5 8.1 27.8 9.2L32.1 24.4V32.0H28V24.4L25.3 7.6H25.8Z" fill="#000000" opacity="0.18"/>
        <line x1="16.2" y1="24.4" x2="31.8" y2="24.4" stroke="#000000" stroke-width="0.85" opacity="0.12"/>
        <rect x="15.9" y="30.2" width="16.2" height="1.8" fill="#000000" opacity="0.12"/>
        <path d="M14.4 31.6H33.6V96H14.4V31.6Z" fill="var(--p-body)"/>
        <path d="M16.6 31.6H19V96H16.6V31.6Z" fill="var(--p-body-hi)"/>
        <path d="M29.5 31.6H33.6V96H29.5V31.6Z" fill="var(--p-body-sh)"/>
        <rect x="14.4" y="35.8" width="19.2" height="3.0" fill="var(--pen-ink)"/>
        <path d="M14.4 43.8C15.8 43.8 16.5 41.4 17.8 41.4C19.1 41.4 19.7 43.8 20.9 43.8C22.2 43.8 22.8 41.4 24 41.4C25.2 41.4 25.8 43.8 27.1 43.8C28.3 43.8 28.9 41.4 30.2 41.4C31.5 41.4 32.2 43.8 33.6 43.8" stroke="var(--pen-ink)" stroke-width="1.5" stroke-linecap="butt"/>
        <rect x="14.4" y="46.4" width="19.2" height="2.6" fill="var(--pen-ink)"/>
        <rect x="16.6" y="35.8" width="2.4" height="13.2" fill="#ffffff" opacity="0.16"/>
        <rect x="29.5" y="35.8" width="4.1" height="13.2" fill="#000000" opacity="0.18"/>
        <ellipse cx="24" cy="57.5" rx="5.5" ry="2.8" stroke="var(--p-seam)" stroke-width="1.05"/>
        <line x1="14.7" y1="32.2" x2="33.3" y2="32.2" stroke="var(--p-seam)" stroke-width="0.9"/>
        <path d="M14.4 31.6H33.6V96H14.4V31.6Z" fill="none" ${E}/>`);
    case 7: // 激光笔 · 聚光发射头、金属锥罩与哑光按压机身
      return svg(`
        <circle cx="24.0" cy="11.2" r="5.0" fill="var(--pen-ink)" opacity="0.14"/>
        <circle cx="24.0" cy="11.2" r="4.8" stroke="var(--pen-ink)" stroke-width="1.05" opacity="0.46"/>
        <path d="M19.9 19.4H28.1L32.6 31.4H15.4L19.9 19.4Z" fill="var(--p-metal)"/>
        <path d="M21.2 19.4H23L19.8 31.4H17.5L21.2 19.4Z" fill="var(--p-metal-hi)"/>
        <path d="M26.1 19.4H28.1L32.6 31.4H28.7L26.1 19.4Z" fill="var(--p-metal-sh)"/>
        <line x1="18.5" y1="23.8" x2="29.5" y2="23.8" stroke="var(--p-seam)" stroke-width="1.0"/>
        <path d="M19.9 19.4H28.1L32.6 31.4H15.4L19.9 19.4Z" fill="none" ${E}/>
        <path d="M20.6 19.0H27.4L26.8 21.4H21.2L20.6 19.0Z" fill="#141822"/>
        <ellipse cx="24.0" cy="20.1" rx="2.1" ry="0.95" fill="var(--pen-ink)"/>
        <path d="M23.2 20.0L23.6 12.6H24.4L24.8 20.0H23.2Z" fill="var(--pen-ink)" opacity="0.54"/>
        <circle cx="24.0" cy="11.2" r="2.35" fill="var(--pen-ink)"/>
        <circle cx="23.5" cy="10.7" r="0.85" fill="#ffffff" opacity="0.74"/>
        <path d="M15.4 31.4H32.6V96H15.4V31.4Z" fill="var(--p-dark)"/>
        <path d="M17.3 31.4H19.6V96H17.3V31.4Z" fill="var(--p-dark-hi)"/>
        <path d="M28.7 31.4H32.6V96H28.7V31.4Z" fill="var(--p-dark-sh)"/>
        <rect x="15.4" y="33.4" width="17.2" height="3.4" fill="var(--pen-ink)"/>
        <rect x="17.3" y="33.4" width="2.3" height="3.4" fill="#ffffff" opacity="0.22"/>
        <rect x="28.7" y="33.4" width="3.9" height="3.4" fill="#000000" opacity="0.22"/>
        <line x1="15.7" y1="31.4" x2="32.3" y2="31.4" stroke="var(--p-seam)" stroke-width="1.0"/>
        <rect x="20.4" y="41.8" width="7.2" height="13.8" rx="3.6" fill="var(--p-dark-sh)" stroke="var(--p-metal-sh)" stroke-width="0.9"/>
        <circle cx="24.0" cy="45.6" r="2.15" fill="var(--pen-ink)"/>
        <circle cx="23.4" cy="45.0" r="0.65" fill="#ffffff" opacity="0.55"/>
        <line x1="22.4" y1="51.6" x2="25.6" y2="51.6" stroke="var(--p-metal)" stroke-width="1.15" stroke-linecap="round" opacity="0.65"/>
        <path d="M18.7 60.6H29.3M18.7 63.8H29.3" stroke="var(--p-metal-sh)" stroke-width="0.9" stroke-linecap="round" opacity="0.4"/>
        <path d="M15.4 31.4H32.6V96H15.4V31.4Z" fill="none" ${E}/>`);
    case 8:
      return svg(eraserArtwork(E));
  }
}

// The tray crops at y=54 at rest, y=68 when selected. Keep the material
// transition visible in both positions, and reserve the lower strip for detail.
function eraserArtwork(edge) {
  // A · 石墨纸套. Continue the rubber behind the thumb notch.
  const rubber = 'M13 38V14.8Q13 12.5 15.2 12.1L32.5 8.7Q35 8.2 35 11V38Z';
  const notch = 'H18C20.1 37.5 25.9 37.5 28 33.6';
  const sleeve = `M12 33.6${notch}H36V96H12Z`;
  return `
    <path d="${rubber}" fill="var(--p-rubber)"/>
    <path d="M13 16.4V14.8Q13 12.5 15.2 12.1L32.5 8.7Q35 8.2 35 11L30 13.1Z" fill="var(--p-rubber-hi)"/>
    <path d="M15.2 16L18 15.4V34H15.2Z" fill="var(--p-rubber-hi)" opacity=".8"/>
    <path d="M30 13.1L35 11V34H30Z" fill="var(--p-rubber-sh)"/>
    <path d="M13.2 16.4L30 13.1V33.6" stroke="var(--p-metal-sh)" stroke-width=".8" opacity=".32"/>
    <path d="M13 33.6${notch}H35V38H13Z" transform="translate(0 -1.5)" fill="#152349" opacity=".16"/>
    <path d="${rubber}" ${edge}/>
    <path d="${sleeve}" fill="var(--p-sleeve)"/>
    <path d="M12 40H36V42H12Z" fill="var(--p-metal-hi)"/>
    <path d="M12 43H36V47.5H12Z" fill="var(--p-eraser-accent)"/>
    <path d="M14.5 33.6H17.2V96H14.5Z" fill="#fff" opacity=".1"/>
    <path d="M30.5 33.6H36V96H30.5Z" fill="#060d21" opacity=".32"/>
    <path d="M21.4 62Q17 54 18.8 55L26 60.8Q27.6 61.8 24.8 54.8" stroke="var(--p-metal)" stroke-width="1.65" stroke-linecap="round" opacity=".82"/>
    <path d="${sleeve}" ${edge}/>`;
}

// The fixed eraser is outside the reorderable track.
function bindPenRack(scroll, hideTip = () => {}, signal) {
  const track = scroll.querySelector('.hd-pen-track');
  const reduceMotion = matchMedia('(prefers-reduced-motion: reduce)');
  function fade() {
    const left = scroll.scrollLeft > 2;
    const right = scroll.scrollWidth - scroll.clientWidth - scroll.scrollLeft > 2;
    scroll.dataset.fade = left ? right ? 'both' : 'left' : right ? 'right' : 'none';
  }
  function reveal(btn, instant = false) {
    if (!track.contains(btn)) return;
    const width = btn.getBoundingClientRect().width;
    if (!width) return;
    const x = btn.offsetLeft - scroll.scrollLeft;
    if (x >= -1 && x + width <= scroll.clientWidth + 1) return;
    const visible = Math.floor(scroll.clientWidth / width);
    const left = x < 0 ? btn.offsetLeft : btn.offsetLeft - (visible - 1) * width;
    scroll.scrollTo({left, behavior: instant || reduceMotion.matches ? 'instant' : 'smooth'});
  }

  // Don't move a half-visible target between pointerdown and click.
  track.addEventListener('focusin', event => {
    if (event.target.matches('button:focus-visible')) reveal(event.target, true);
  });
  // A short swipe scrolls. Only a stationary hold lets a pen change position.
  // Keep the pressed button in the DOM until release so pointer capture survives.
  const key = 'axiom.demo.pen-order.v1';
  const buttons = () => Array.from(track.children);
  const id = button => button.dataset.brushIdx;
  const save = () => {
    try { localStorage.setItem(key, JSON.stringify(buttons().map(id))); } catch {}
  };
  const byId = new Map(buttons().map(b => [id(b),b]));
  try {
    const saved = JSON.parse(localStorage.getItem(key));
    if (Array.isArray(saved) && saved.length === byId.size && new Set(saved).size === byId.size &&
        saved.every(k => byId.has(k))) track.append(...saved.map(k => byId.get(k)));
  } catch {} // Data URLs and private browsing may disallow preferences.
  const status = document.createElement('span');
  status.className = 'hd-rack-status';
  status.setAttribute('role','status');
  scroll.after(status);
  for (const b of buttons()) {
    b.setAttribute('aria-description','长按拖动排序，也可按 Alt 加左右方向键移动');
    b.setAttribute('aria-keyshortcuts','Alt+ArrowLeft Alt+ArrowRight');
  }
  function commit(b, to, keepFocus) {
    const order = buttons().filter(item => item !== b);
    track.insertBefore(b, order[to] || null);
    save();
    status.textContent = b.getAttribute('aria-label') + '已移至第 ' + (to + 1) + ' 位';
    if (keepFocus) b.focus({preventScroll:true});
    reveal(b,true);
  }
  let drag, frame, wheelEnd;
  track.addEventListener('keydown', e => {
    if (!e.altKey || drag || !['ArrowLeft','ArrowRight'].includes(e.key)) return;
    const i = buttons().indexOf(e.target);
    if (i < 0) return;
    e.preventDefault();
    const to = i + (e.key === 'ArrowLeft' ? -1 : 1);
    if (track.children[to]) commit(e.target,to,true);
  });
  function start(mode) {
    clearTimeout(drag.timer);
    drag.mode = mode;
    track.setPointerCapture(drag.id);
    scroll.classList.add('dragging');
    hideTip();
    if (mode === 'sort') {
      drag.items = buttons();
      drag.from = drag.to = drag.items.indexOf(drag.btn);
      drag.width = drag.btn.getBoundingClientRect().width;
      drag.btn.classList.add('hd-held');
      scroll.classList.add('sorting');
      status.textContent = '左右拖动调整位置，松开完成';
    }
  }
  function arrange(now) {
    const d = drag;
    const box = scroll.getBoundingClientRect();
    const edge = Math.min(d.width * .55,24);
    const speed = d.x < box.left + edge ? -1 : d.x > box.right - edge ? 1 : 0;
    if (speed && d.moved) scroll.scrollLeft += speed * Math.min(9, (now - d.tick) * .24);
    d.tick = now;
    const dx = d.x - d.start + scroll.scrollLeft - d.left;
    const offset = Math.max(-d.from*d.width,Math.min(dx,(d.items.length-1-d.from)*d.width));
    const to = Math.round(d.from + offset/d.width);
    d.btn.style.transform = 'translateX(' + offset + 'px)';
    if (to !== d.to) {
      d.to = to;
      d.items.forEach((b,i) => {
        if (b === d.btn) return;
        const shift = i > d.from && i <= to ? -1 : i < d.from && i >= to ? 1 : 0;
        b.style.transform = shift ? 'translateX(' + shift*d.width + 'px)' : '';
      });
    }
    frame = requestAnimationFrame(arrange);
  }
  track.addEventListener('pointerdown', e => {
    const btn = e.target.closest('button');
    if (drag || !btn || btn.disabled || e.button || !e.isPrimary) return;
    drag = {id:e.pointerId, btn, start:e.clientX, y:e.clientY, left:scroll.scrollLeft, x:e.clientX, speed:0};
    drag.timer = setTimeout(() => {
      start('sort');
      drag.tick = performance.now();
      frame = requestAnimationFrame(arrange);
    }, 360);
  });
  track.addEventListener('contextmenu', e => e.preventDefault());
  window.addEventListener('pointermove', e => {
    if (drag?.id !== e.pointerId) return;
    const dx = e.clientX - drag.start;
    if (!drag.mode && Math.hypot(dx,e.clientY - drag.y) < 6) return;
    if (!drag.mode) start('scroll');
    drag.time = e.timeStamp;
    drag.speed = drag.x - e.clientX;
    drag.x = e.clientX;
    drag.moved ||= Math.abs(dx) > 3;
    if (drag.mode === 'scroll') scroll.scrollLeft = drag.left - dx;
  },{signal});
  function finish(apply) {
    const d = drag;
    if (!d) return;
    clearTimeout(d.timer);
    cancelAnimationFrame(frame);
    if (d.mode === 'sort') {
      if (apply) {
        arrange(performance.now());
        cancelAnimationFrame(frame);
      }
      d.items.forEach(b => b.style.transform = '');
      d.btn.classList.remove('hd-held');
    }
    drag = null;
    scroll.classList.remove('dragging','sorting');
    if (track.hasPointerCapture(d.id)) track.releasePointerCapture(d.id);
    if (d.mode === 'sort') {
      status.textContent = '';
      if (apply && d.from !== d.to) commit(d.btn,d.to,false);
      else if (!apply) scroll.scrollLeft = d.left;
    } else if (d.mode === 'scroll' && apply && !reduceMotion.matches) {
      const momentum = performance.now() - d.time < 70 ? d.speed * 5 : 0;
      scroll.scrollTo({left:scroll.scrollLeft + momentum,behavior:'smooth'});
    }
  }
  for (const type of ['pointerup','pointercancel','lostpointercapture']) {
    window.addEventListener(type, e => {
      if (drag?.id === e.pointerId) finish(type === 'pointerup');
    },{signal});
  }
  window.addEventListener('keydown', e => {
    if (drag && e.key === 'Escape') {e.preventDefault(); finish(false);}
  },{capture:true,signal});
  window.addEventListener('blur', () => finish(false),{signal});
  scroll.addEventListener('wheel', e => {
    e.stopPropagation();
    e.preventDefault();
    if (drag) return;
    // Collect small trackpad deltas before snapping to the nearest pen.
    scroll.classList.add('wheeling');
    clearTimeout(wheelEnd);
    wheelEnd = setTimeout(() => scroll.classList.remove('wheeling'), 120);
    const delta = Math.abs(e.deltaX) > Math.abs(e.deltaY) ? e.deltaX : e.deltaY;
    scroll.scrollLeft += delta * (e.deltaMode === 1 ? 18 : 1);
  }, {passive:false});

  scroll.addEventListener('scroll', fade, {passive: true});
  const observer = new ResizeObserver(() => {
    const active = track.querySelector('[aria-pressed=true]');
    if (active) reveal(active, true);
    fade();
  });
  observer.observe(scroll);
  signal?.addEventListener('abort', () => {
    finish(false);
    clearTimeout(wheelEnd);
    observer.disconnect();
  }, {once:true});
  return reveal;
}

export {BRUSH_META, RACK_ORDER, ERASER_SETTINGS_ICON, physicalToolSVG, bindPenRack};
