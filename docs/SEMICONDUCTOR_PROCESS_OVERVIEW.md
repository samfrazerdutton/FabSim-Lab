# Semiconductor manufacturing context

Background for a reader who knows software but not wafer fabs, covering only
what FabSim-Lab actually models and why those parts matter for the software.

> Everything here is publicly documented general process knowledge. FabSim-Lab
> models a *class* of equipment: no vendor's tool, no proprietary recipe, and
> no calibrated data. Figures given are representative orders of magnitude, not
> specifications.

---

## The flow

A 300 mm silicon wafer passes through hundreds of process steps on its way to
becoming finished die. The sequence repeats a basic cycle:

```mermaid
flowchart LR
    DEP["deposition<br/>grow a film"] --> LITHO["lithography<br/>pattern a resist mask"]
    LITHO --> ETCH["etch<br/>remove material<br/>where the mask is open"]
    ETCH --> CLEAN["clean / strip"]
    CLEAN --> METRO["metrology<br/>measure"]
    METRO --> INSP["inspection<br/>find defects"]
    INSP -->|"next layer"| DEP
    INSP -->|"out of spec"| REWORK["rework or scrap"]

    style DEP fill:#e8f4ea,stroke:#2d6a4f
    style ETCH fill:#e8f4ea,stroke:#2d6a4f
    style INSP fill:#fff3cd,stroke:#856404
```

FabSim-Lab models the green steps (**plasma etch** and **deposition**) in
FabTwin, and the amber step (**inspection**) is what WaferVision will do.
Lithography, cleaning and metrology are out of scope.

Economically the thing to understand is that **a wafer accumulates enormous
value as it progresses**. Scrapping a wafer at layer 40 destroys weeks of
processing. That is why equipment software is biased so heavily toward
detecting a drifting tool *before* it damages product, and why a false alarm
that stops a tool unnecessarily is also expensive. Both error directions cost
real money, which is why FabPredict is specified to measure false-positive rate
alongside detection latency rather than reporting only the latter.

---

## Plasma etch, in one page

Etching removes material from the wafer surface where the lithographic mask
leaves it exposed. Plasma etch does this by striking a low-pressure discharge
in a reactive gas: ions accelerate toward the wafer and drive a chemical
reaction at the surface, producing a volatile product that is pumped away.

What a tool must control simultaneously:

| Quantity | Typical operating range | Why it matters |
|---|---|---|
| Chamber pressure | 1–10 Pa (≈10–75 mTorr) | sets the ion mean free path, so it controls directionality and uniformity |
| Gas flow | 50–500 sccm | supplies reactant; with pressure it sets residence time |
| RF power | 300–3000 W | sets ion flux and energy, the main lever on etch rate |
| Chuck temperature | 290–350 K | sets the surface reaction rate through an Arrhenius dependence |
| Backside helium | 0.5–2 kPa | conducts heat from wafer to chuck; **without it the wafer overheats** |

These are strongly coupled, which is the whole reason a digital twin of the
equipment is interesting. Raising RF power raises the etch rate *and* heats the
wafer, which raises the rate again through the Arrhenius term. Changing flow
changes pressure, which the throttle valve must correct for, which changes the
uniformity profile. FabTwin reproduces this coupling — see
[`projects/fabtwin/docs/MODELS.md`](../projects/fabtwin/docs/MODELS.md).

### What "good" means

Two numbers judge an etch:

* **Depth** — how much was removed, against the recipe target. A typical
  tolerance is a few percent.
* **Uniformity** — how consistent that depth is across the wafer, usually
  quoted as 1-sigma non-uniformity in percent, with a spec of a couple of
  percent or better.

A tool can hit its depth target and still fail on uniformity, which is why
FabTwin tracks per-radial-zone thickness rather than a single number, and why
its `process_result` payload carries both.

### The vacuum system

Etch happens in vacuum, which means every wafer involves moving between
atmosphere and about 10⁻² Pa and back.

```mermaid
flowchart LR
    ATM["atmosphere<br/>101325 Pa"] -->|"roughing pump<br/>~12 L/s"| TRANS["transfer pressure<br/>~0.5 Pa"]
    TRANS -->|"turbomolecular pump<br/>~1200 L/s"| BASE["base pressure<br/>~10⁻⁴ Pa"]
    BASE -->|"process gas in,<br/>throttle valve partly closed"| PROC["process pressure<br/>1–10 Pa"]
```

Two pumps in series because no single pump spans eight orders of magnitude: a
roughing pump works in viscous flow near atmosphere, a turbomolecular pump in
molecular flow below about 1 Pa. A **throttle valve** between chamber and pump
is what actually sets process pressure: the pump runs flat out and the valve
chokes it.

The governing relation is the throughput equation, and it is simple enough to
be worth knowing:

$$P = \frac{Q}{S_{eff}}$$

Pressure equals gas throughput divided by effective pumping speed. A process
engineer picking a throttle position is solving this. So is FabTwin's pressure
control loop.

**This is also where the most useful diagnostic insight in the whole project
comes from.** If a chamber develops a leak, $Q$ rises. The control loop opens
the throttle to raise $S_{eff}$ and holds $P$ at target. Pressure telemetry
looks *fine*. The valve position does not. Only when the valve runs out of
travel does pressure itself move — by which point the leak is large.

> **The actuator moves before the process variable.** Watching the actuator
> gives you weeks of warning; watching the process variable gives you hours.

That asymmetry is real on production equipment, it is the reason actuator
telemetry is collected at all, and it is why FabTwin simulates its control loops
rather than snapping the process variable to setpoint — the asymmetry simply
does not exist in a simulator that skips the loop.

### Thermal management

The wafer must be held at a controlled temperature while absorbing hundreds of
watts of plasma heat. It is clamped to an **electrostatic chuck** (ESC) which
is heated and chilled, and the thermal contact between wafer and chuck is made
by a few kPa of **helium on the wafer backside** — gas conduction, because
solid-to-solid contact between two polished surfaces conducts poorly in vacuum.

The time constants separate usefully:

| Node | Heat capacity | Time constant |
|---|---|---|
| Wafer (300 mm, 775 µm Si) | 89 J/K | ~1.3 s |
| Chuck (a few kg of aluminium) | ~4500 J/K | ~60 s |

A fast wafer and a slow chuck means a thermal fault appears in one before the
other, with a measurable delay — which is a genuine diagnostic signal and
something FabPredict should be able to exploit.

Losing backside helium is a serious failure: the wafer decouples from the chuck
and heats far faster under the same plasma load. FabTwin models the helium
coupling as pressure-dependent precisely so that this failure mode behaves
correctly.

---

## The cluster tool

Process modules are expensive and the vacuum transition is slow, so modules are
clustered around a shared central vacuum transfer chamber.

```mermaid
flowchart TB
    FOUP[("FOUP<br/>25 wafers<br/>atmosphere")]
    subgraph locks ["load locks"]
        LL1["LL-01"]
        LL2["LL-02"]
    end
    TC{{"transfer chamber<br/>vacuum robot"}}
    PM1["process module 1"]
    PM2["process module 2"]
    PM3["process module 3"]

    FOUP <--> LL1
    FOUP <--> LL2
    LL1 <--> TC
    LL2 <--> TC
    TC <--> PM1
    TC <--> PM2
    TC <--> PM3
```

A **FOUP** is the sealed carrier wafers travel the fab in — 25 slots for
300 mm. A **load lock** is a small chamber that cycles between atmosphere and
vacuum so the process modules never have to: the modules stay under vacuum
permanently, and only the lock pumps and vents.

Two scheduling facts follow, and both matter for software:

* **The robot is a serialized resource.** One wafer moves at a time. Chamber
  utilization is therefore bounded by transport, not by recipe time, and a tool
  with three modules does not get three times the throughput of one. FabTwin
  models this explicitly, which is why a robot-slowdown fault costs 7%
  throughput in the demo while no chamber looks unhealthy at all.
* **The load lock is often the bottleneck**, because it pumps and vents for
  every wafer. Two locks let one pump while the other vents — which is why real
  tools have two, and why the count is configurable in FabTwin.

Throughput is quoted in **wafers per hour**. A tool at 60 wph is spending about
a minute per wafer including all transport and both vacuum transitions.

---

## What actually goes wrong

Equipment faults are mostly **slow**, which is what makes prediction possible
and worthwhile:

| Failure | Develops over | Observable early in |
|---|---|---|
| Heater element degradation | weeks | ESC thermal power rising toward its limit |
| Chamber or valve seal leak | weeks–months | throttle position opening; pump-down time lengthening |
| MFC calibration drift | months | **not the flow signal** — only pressure and valve position |
| Pump bearing wear | months | vibration RMS, motor current, rotor speed, moving together |
| RF match degradation | weeks | reflected power rising while forward power is unchanged |
| Throttle valve hunting | sudden onset | pressure oscillation at the valve's period |

Three of these are instructive enough to be worth stating as principles, and
all three are modelled in FabTwin:

**The actuator leads the process variable.** Covered above. True for the heater,
the throttle and the match network.

**The most dangerous faults are the invisible ones.** An MFC that delivers 10%
less than it reports is not detectable in the flow signal *at all* — the
indication is exactly at setpoint. It is visible only as a pressure shift and a
valve-position change, and only if you are looking at the relationship between
signals rather than at each signal alone.

**One cause can move several signals together.** Bearing wear raises vibration
and motor current while lowering rotor speed. Three thresholds would each fire
late; a model of the *correlation* fires early. This is the clearest case where
a multivariate detector genuinely beats a set of independent thresholds, which
is why FabTwin models it that way.

### Why interlocks are a separate layer

Some conditions are not "drifting" but "stop now": pressure outside the plasma
window, chuck over-temperature, reflected power above a limit, a door open under
vacuum. These are **interlocks**, and the engineering requirement is that
ordinary application commands cannot bypass them.

That requirement is why FabSim-Lab splits FabControl from FabTwin.
`fabtwin::Chamber` enforces its own *equipment* limits — the physical envelope —
and puts itself into a faulted state that refuses further work when one is
exceeded. But it does not decide whether it is *allowed* to process; that is
FabControl's job, in a separate component, with the interlock evaluation inside
the state-transition guard. A simulator where the physics can bypass the
interlocks would teach the wrong lesson.

One subtlety worth recording, because it was a real bug: a reflected-power
interlock cannot be enforced during the matching network's tune-in transient.
A match starts every setpoint change deliberately detuned and settles over a
few hundred milliseconds. An interlock that ignores that trips every recipe on
a perfectly healthy tool. Interlocks have to be phase-aware.

---

## Wafer inspection

After processing, wafers are inspected for defects. What inspection looks for:

| Defect class | Appearance | Usual cause |
|---|---|---|
| Particle | small, roughly circular | contamination from the chamber or handling |
| Scratch | long, thin, high aspect ratio | mechanical handling damage |
| Surface irregularity | diffuse, low contrast | residue, incomplete clean |
| Pattern anomaly | periodic structure broken | lithography or etch problem |
| Missing region | large area wrong | film adhesion failure, severe process excursion |

The useful output is not a defect count but a **wafer map**: where the defects
are. Spatial signature identifies cause. A ring of defects at a fixed radius
points at a process non-uniformity; a cluster at one edge points at handling; a
random scatter points at ambient particles.

This is why FabTwin's inspection hook hands over the **per-radial-zone** process
result rather than a single number. WaferVision can then place
process-signature defects where the physics says they belong, instead of
scattering them at random — which makes a detection result about something
real.

Inspection is also a genuine high-throughput image-processing problem: large
images, a fixed cycle-time budget, and operations (filtering, thresholding,
morphology, connected-component labelling) that are data-parallel. That is why
WaferVision is the GPU project.

---

## Why cross-facility analytics needs cryptography

Yield and defect data is among the most commercially sensitive information a
fab has. It reveals process maturity, capacity and competitive position.

Yet there is real value in aggregate comparison: a facility would like to know
whether its defect rate is above or below the industry mean, or whether an
equipment problem is specific to its tool or common across installations.

Normally that needs a trusted third party holding everyone's raw data — which
is exactly what nobody will agree to.

**Homomorphic encryption** changes the shape of the problem. Each facility
encrypts its statistics; the analytics service computes the aggregate **on the
ciphertexts**, never seeing a plaintext; only an authorized evaluator holding
the key decrypts the final aggregate. **CKKS** is the scheme suited to this
because it works on vectors of approximate real numbers, which is what
production statistics are.

It is not free, and FabCrypt documents the costs rather than glossing them:
CKKS arithmetic is approximate, multiplicative depth is bounded by the chosen
parameters, scale management is the implementer's responsibility, and key
custody is a real problem that the mathematics does not solve. The threat model
will be stated precisely, because "we used homomorphic encryption" is not by
itself a privacy guarantee.

---

## Glossary

| Term | Meaning |
|---|---|
| **sccm** | standard cm³/min — gas flow at standard conditions. 1 sccm ≈ 1.689 × 10⁻³ Pa·m³/s of throughput |
| **mTorr** | millitorr, a pressure unit still common in the industry. 1 Torr = 133.3 Pa |
| **FOUP** | front-opening unified pod — the sealed 25-slot carrier wafers travel in |
| **load lock** | small chamber that cycles atmosphere ↔ vacuum so the process modules never have to |
| **ESC** | electrostatic chuck — clamps the wafer electrostatically and sets its temperature |
| **backside helium** | gas-conduction thermal contact between wafer and chuck |
| **throttle valve** | variable conductance between chamber and pump; what actually sets process pressure |
| **turbopump** | turbomolecular pump, works in molecular flow below ~1 Pa |
| **match network** | tunable impedance matching between RF generator and plasma |
| **reflected power** | RF power returned by a mismatched load; forward minus reflected is delivered |
| **recipe** | the timed sequence of setpoints that defines a process step |
| **non-uniformity** | spread of a result across the wafer, usually 1-sigma as a percentage of the mean |
| **interlock** | a condition that blocks an operation for safety or equipment protection |
| **wafer map** | spatial plot of where defects are on a wafer; the signature identifies cause |
| **wph** | wafers per hour — the throughput figure of merit for a tool |

## Further reading

Standard references for the physics the models are built from:

* A. Roth, *Vacuum Technology* — the throughput equation, conductances in
  series, pumping regimes.
* M. A. Lieberman & A. J. Lichtenberg, *Principles of Plasma Discharges and
  Materials Processing* — the discharge physics the rate model abstracts away.
* F. P. Incropera & D. P. DeWitt, *Fundamentals of Heat and Mass Transfer* —
  lumped-capacitance analysis and its validity conditions.
* SEMI standards define the 300 mm wafer and FOUP geometry quoted above.
