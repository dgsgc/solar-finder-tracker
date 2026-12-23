# The finder in 3D

`sft-3d.html` is a 3D view of the finder you can spin, take apart (slider) and see through, with a note on each
part. It uses three.js 0.147 from jsDelivr, as the dew controller's case page does, and `models.js`.

- `assembled/*.stl`: the owner's print files exported from Tinkercad in their assembled places (13 Dec 2026).
- `build_viewer.py`: makes `models.js` from them, plus simple stand-ins for the board, camera, lens and film
  (placed by eye), and the two optional risers from `../sft-riser-*.stl`, moved so the finder's foot sits in
  each one's shoe. Run it again after changing a part: `python3 solar-finder/cad/print/viewer/build_viewer.py`.
- For the website: everything the page needs is `#sft3d-stage`, the `.sft3d-card` controls, their styles and the
  script at the end of `sft-3d.html`, with `models.js` next to the page.
- Parts with `hidden: true` (the risers) start unticked; ticking one riser unticks the other. Parts with `drop`
  move down, not forward, as the slider takes the finder apart. A viewer that can't untick parts (the project
  page's small one) should skip hidden parts.
