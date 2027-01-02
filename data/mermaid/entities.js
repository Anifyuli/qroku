// The one function that beautiful-mermaid takes from the package "entities".
const names = { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'" }
export const decodeXML = s => s.replace(/&(?:#x([0-9a-f]+)|#(\d+)|(\w+));/gi, (all, hex, dec, name) => name ? names[name] ?? all : String.fromCodePoint(hex ? parseInt(hex, 16) : +dec))
