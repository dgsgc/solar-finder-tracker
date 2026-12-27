# The finder in 3D

`sft-3d.html` is a 3D view of the finder you can spin, take apart (slider) and see through, with a note on each
part. It uses three.js 0.147 from jsDelivr, as the dew controller's case page does, and `models.js`.

- `build_viewer.py`: makes `models.js` from the print files (`../sft-*.stl`), each moved into its place, plus simple
  stand-ins for the board, camera, lens and film (placed by eye). Run it again after changing a part:
  `python3 cad/print/viewer/build_viewer.py`.
- For the website: everything the page needs is `#sft3d-stage`, the `.sft3d-card` controls, their styles and the
  script at the end of `sft-3d.html`, with `models.js` next to the page.
- Parts with `hidden: true` (the large riser and the black cap) start unticked; ticking one riser unticks the other. Parts with `drop`
  move down, not forward, as the slider takes the finder apart. A viewer that can't untick parts (the project
  page's small one) should skip hidden parts.
- `swap` lists the parts that come off when this one is ticked: the black cap takes the place of the solar cap, film and insert,
  and unticking it puts them back.
