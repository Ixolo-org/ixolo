# MINIX desktop build: no-op stand-in for ECM's ECMGenerateQDoc module.
#
# ECMGenerateQDoc first shipped in ECM 6.11, but our pinned ECM is 6.10.
# kirigami-addons 1.9.0 includes it, and calls ecm_generate_qdoc() in every
# subdirectory, although it accepts KF 6.5.  The function only generates
# API documentation with qdoc, which this build never produces, so here it
# does nothing.  Put this directory on CMAKE_MODULE_PATH only for projects
# that need it; with ECM 6.11 or later the real module should be used.

function(ecm_generate_qdoc)
endfunction()
