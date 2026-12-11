// parterre's printed manual: what the Markdown here becomes. The PDF builder
// is the website's (VFM-Website/tools/docs/pdf.mjs, shared by every
// project); vfmod.com/parterre/ publishes the page and the PDF. To proof it
// here, with VFM-Website (and greenhouse, whose manual it includes)
// checked out beside this repo:
//   node ../VFM-Website/tools/docs/pdf.mjs docs/manual/books.mjs
export default {
  name: "parterre",
  what: "parterre · iii firmware for grid controllers",
  site: "vfmod.com/parterre",
  back: "../brand/parterre-icon.svg", // the back cover's picture
  cover: '<img src="../brand/parterre-icon.svg" alt="">',
  look: "badge", // the icon, straight, in the middle of the cover's top
  caption: "a formal garden bed, sixteen by eight",
  colours: { plum: "#1f3a55", night: "#0a121b", seed: "#c27a1a", amber: "#ffb347" },
  books: {
    "Manual.md": { out: "parterre-manual.pdf", kind: "User manual" },
  },
};
