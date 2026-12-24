# Documentation

The pages under `Documentation/applications/` are the applications pages of
the NuttX documentation.

The documentation build is in the nuttx repository. Its guide is
`Documentation/contributing/documentation.rst` there:
https://nuttx.apache.org/docs/latest/contributing/documentation.html

To build the documentation with these pages:

1. Put this tree next to nuttx as `apps`, or set `NUTTX_APPS_DIR` to this
   tree.
2. Run `make html` in `nuttx/Documentation`.
