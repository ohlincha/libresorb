# <img src="resources/icon.png" width="48" align="center"> LibreSorb

Open software for gas sorption (BET surface area, pore size) on the TriStar 3000 analyser and the SmartPrep
degasser. Cross-platform (Windows, macOS, Linux), in the family of LibreUVVis and LibreIR.

**Status: early design.** Nothing here talks to an instrument yet.

![Analysis window (mock-up)](docs/screenshots/mockup-analysis.png)

*Mock-up of the analysis window; the program itself is not built yet.*

- `docs/mockups/`: window mock-ups for the planned program (degas and analysis as separate steps, three
  analysis ports, six degas stations, results with BET, t-plot and BJH).
- `engine/`: the calculation engine as a Python reference implementation (BET, single-point BET, Langmuir,
  thickness curves, t-plot, BJH adsorption and desorption, total pore volume). It reproduces the instrument's
  own reports to the printed digits on instrument reports. It will be ported to C++ for the program.

Planned: the program itself (C++/Qt 6) with an offline simulator, import of existing .SMP sample files, and
the instrument command layer last.

The instrument's controller firmware is the manufacturer's: it is not, and will not be, part of this
repository. If the program needs it, it reads it from the user's own installation at run time.

C. André Ohlin, Umeå University. MIT licence.
