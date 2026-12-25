# Calculations and assessment

![BET with its fit range (simulated)](screenshots/results-bet.png)

The formulas, their sources and every choice of interpretation are in [engine/README.md](../engine/README.md).

## Assessment

Every sample gets a plain reading of its isotherm:

- the isotherm and hysteresis type (IUPAC 2015) and what they indicate
- which results suit the sample and which mean little, for example BJH on a sample without mesopores
- the ISO 9277 criteria for the BET range, and the longest range that meets them
- a loop that closes near P/P₀ 0.42 (nitrogen): the BJH desorption peak near 4 nm is then an artefact
- whether there is enough surface in the tube
- what to change in the next measurement

The limits it uses are rules of thumb, listed in [engine/README.md](../engine/README.md).

## Material

The material is optional: carbon, silica, oxide, zeolite, MOF, clay, iron/manganese oxide, other mineral, cellulose or polymer. LibreSorb
then proposes a degas and an analysis method, chooses the NLDFT kernel, and adds what matters for the material, such as a degas that is
too hot for it.

## NLDFT

The kernels are our own, for nitrogen at 77 K: slit pores in carbon and cylindrical pores in silica, each for the equilibrium and the
adsorption branch. Without a material, LibreSorb uses silica cylinders when the isotherm has a hysteresis loop and carbon slits for type I.
The kernels recover known distributions from their own isotherms. They have not been compared with published kernels or reference materials.

## t-plot

Thickness curves: Harkins–Jura, Halsey, Broekhoff–de Boer and STSA carbon black. The micropore area is left out when the micropore volume is
negative.

## Several samples

Ctrl-click up to 8 samples in *Results* to overlay them.

- **f-ratio**: the isotherm divided by that of a non-porous reference.
- **Heat of adsorption**: the isosteric heat (Clausius–Clapeyron), from isotherms of one sample at two or more temperatures.
