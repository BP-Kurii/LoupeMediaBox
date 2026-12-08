# libjpeg-turbo test images

`testorig.jpg`, `testimgari.jpg` (arithmetic coding), `testorig12.jpg` (12-bit) and
`testorig.ppm` come from libjpeg-turbo 3.1.0 (`testimages/`), made by the Independent JPEG
Group's software. They are used unchanged as test data, under the IJG license (README.ijg of
libjpeg-turbo): "This software is based in part on the work of the Independent JPEG Group."
`generate_jpeg_ext_fixtures.py` copies them, with references, into `../jpeg_ext/`.
