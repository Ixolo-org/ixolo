# startplasma: the MINIX Plasma session script (see startplasma.sh) and its
# manual page.  A CMake project only so that its install lands in
# install_manifest.txt, which is where build-desktop.sh collects the image's
# file list from.  Nothing is compiled.
cmake_minimum_required(VERSION 3.16)
project(MinixStartPlasma NONE)

install(PROGRAMS startplasma.sh DESTINATION bin RENAME startplasma)
install(FILES startplasma.1 DESTINATION share/man/man1)
