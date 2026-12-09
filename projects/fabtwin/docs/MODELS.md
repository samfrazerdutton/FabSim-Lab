# FabTwin physical models

## What these models are, and what they are not

Every model here is a **simplified lumped-parameter model of a class of
equipment**, built from textbook relations with coefficients chosen so the
simulation produces output in a physically plausible range.

They are **not calibrated against any real tool**. They do not reproduce any
vendor's equipment and they use no proprietary process recipe. Where a relation
is phenomenological rather than derived — the etch-rate law, most importantly —
this document says so explicitly, and the absolute numbers it produces should
be read as arbitrary.

What the models *are* for: producing internally consistent, causally coupled,
reproducible telemetry in which an injected fault has a physically sensible
signature that a downstream detector has to genuinely find. The value is in the
coupling, not in the numbers. A heater fault moves chuck temperature, which
moves wafer temperature one time constant later, which moves the Arrhenius term
in the rate law, which moves the measured etch depth — because the models are
connected, not because each signal is an independent noise generator with a
ramp added.

| Model | Relation | Status |
|---|---|---|
| Vacuum | throughput equation | textbook, standard form |
| Thermal | lumped capacitance, two nodes | textbook, parameters derived from physical quantities |
| MFC | first-order lag + slew limit | fair reduced model of a real actuator |
| RF | first-order lag + match settling | behavioural model of power delivery |
| Etch/dep rate | power law + Arrhenius | **phenomenological, uncalibrated** |
| Radial profile | imposed polynomial | **imposed, not a transport calculation** |
| Pump health | synthesized from a wear state | **behavioural, not structural** |

---

## 1. Vacuum system

### Governing equation

The vacuum throughput (pump-down) equation:

$$V \frac{dP}{dt} = Q_{in} + Q_{leak} - S_{eff}(P)\,P$$

* $V$ — chamber volume, m³
* $P$ — pressure, Pa
* $Q$ — gas throughput, Pa·m³/s
* $S_{eff}$ — effective volumetric pumping speed at the chamber, m³/s

Steady state is $P = (Q_{in} + Q_{leak}) / S_{eff}$, which is the relation a
process engineer uses to choose a throttle position for a target pressure. The
test `vacuum_steady_state_matches_the_throughput_equation` asserts exactly this,
rather than asserting a remembered number.

### Effective pumping speed

Two elements in series, which is the correct arithmetic for vacuum conductances
in series:

$$\frac{1}{S_{eff}} = \frac{1}{S_{pump}} + \frac{1}{C_{valve}}$$

with $C_{valve} = C_{max}\,(f_{min} + (1 - f_{min})\,x)$ for throttle position
$x \in [0,1]$. A fully closed throttle retains a small conductance, as a real
valve does; a hard zero would make the ODE degenerate.

The pump has two regimes, switched at a crossover pressure:

$$S_{pump}(P) = \begin{cases}
S_{rough} & P > P_{cross} \\
S_{turbo}\left(1 - \dfrac{P_{base}}{P}\right) & P_{base} < P \le P_{cross} \\
0 & P \le P_{base}
\end{cases}$$

The $(1 - P_{base}/P)$ factor is the standard way an ultimate pressure is folded
into a constant-speed pump curve: net throughput vanishes as $P \to P_{base}$.

### Integration

**Analytic, not Euler.** Holding $Q$ and $S_{eff}$ constant across a step, the
ODE has the exact solution

$$P(t + \Delta t) = P_{ss} + \big(P(t) - P_{ss}\big)\,e^{-\Delta t\, S_{eff} / V}$$

This matters. With the throttle wide open, $V/S_{eff} \approx 0.05/1.2 = 42$ ms
against a 50 ms simulation step: explicit Euler would ring, and at the 1 s step
that time acceleration can produce it would diverge outright. The analytic step
is unconditionally stable and exact for a constant-coefficient step.
`vacuum_exponential_step_is_stable_at_a_coarse_step` drives it at 1 s — about
24 time constants — and asserts the trace stays bounded and convergent.

### The floor of a pump-down is not the pump's ultimate pressure

A detail worth stating because it caught out an early version of the tests. The
asymptote of a pump-down is the **hold pressure**, where pumping exactly
balances the leak and outgassing load:

$$Q_{leak} = S_{eff}(P_{hold})\,P_{hold}$$

With the default 2 × 10⁻⁶ Pa·m³/s load that is about 1.02 × 10⁻⁴ Pa, above the
1 × 10⁻⁴ Pa ultimate pressure of the turbo. Below roughly twice the hold
pressure the trace is in its asymptotic tail, where evaluating $S_{eff}$ at the
current pressure makes the step a fixed-point iteration that wobbles at the
1 × 10⁻⁹ relative level. Strict monotonicity is therefore only asserted above
that band.

### Assumptions and their limits

* **Single well-mixed volume.** No spatial pressure gradient, so the model says
  nothing about showerhead-to-exhaust distribution.
* **Isothermal gas** at the wall temperature. Real pump-down is slightly
  non-isothermal.
* **Two regimes only.** A real system also has a transitional
  viscous-to-molecular regime that this does not model.
* **Venting** is a first-order approach to atmosphere. The real process is
  choked-flow limited at the start, so the first instants are over-simplified;
  the tail is right.

### Unit conversion

1 sccm is 1 cm³/min at 101325 Pa, so one sccm of throughput is

$$101325 \times 10^{-6} / 60 = 1.68875 \times 10^{-3}\ \mathrm{Pa\,m^3/s}$$

Getting this wrong by a factor of 60 is the classic error, so
`unit_conversions_round_trip` pins it, and the pump-down test additionally
bounds the time to reach transfer pressure between 10 and 600 s — a check that
catches a units error in either direction.

---

## 2. Thermal system

### Governing equations

Two lumped nodes: the chuck (electrostatic chuck plus its cooled base) and the
wafer.

$$C_c \frac{dT_c}{dt} = P_{thermal} - h_{cool}(T_c - T_{coolant}) - K_{He}(T_c - T_w)$$

$$C_w \frac{dT_w}{dt} = K_{He}(T_c - T_w) + P_{plasma} - \varepsilon\sigma A\,(T_w^4 - T_{wall}^4)$$

### Parameters are derived, not picked

| Quantity | Derivation | Value |
|---|---|---|
| Wafer area | $\pi (0.15)^2$ for a 300 mm wafer | 0.0707 m² |
| Wafer mass | area × 775 µm × 2329 kg/m³ (Si) | 0.128 kg |
| Wafer heat capacity | mass × 700 J/kg/K | **89 J/K** |
| Chuck heat capacity | a few kg of aluminium × 900 J/kg/K | **4500 J/K** |
| Coolant coupling | chosen for a ~60 s chuck time constant | 75 W/K |
| He coupling (full) | ~1000 W/m²/K × 0.0707 m² | 70.7 W/K |

The resulting time constants are **1.3 s for the wafer** and **60 s for the
chuck** — the right separation of scales, and the reason a fault shows up in
one before the other.

### Backside helium coupling

$$K_{He}(p) = K_{min} + (K_{max} - K_{min}) \frac{p}{p + p_{1/2}}$$

A saturating form. This is the dominant heat path by design in a real tool and
is strongly pressure dependent, which the model keeps: with the helium off, the
wafer decouples from the chuck and runs much hotter under plasma load.
`thermal_wafer_heats_under_plasma_and_tracks_the_chuck` asserts that
difference, because losing backside helium is a real and serious failure mode.

### The actuator has authority in both directions

$P_{thermal}$ is **signed**, clamped to $[-1500, 5000]$ W, and is reported as
the `esc_thermal_power` sensor. Positive heats; negative is active cooling by
the chiller. This is what an electrostatic chuck with a recirculating chiller
actually has, and modelling heating only was a mistake worth recording:

Holding 338 K against a 293 K coolant through a 75 W/K coupling needs
$75 \times 45 = 3375$ W of steady heating. A heater-only actuator sized at
3000 W therefore **saturates permanently**, and the chuck settles wherever the
heat balance happens to put it. In the first version of this model that
coincidentally landed near the setpoint, which hid the fact that the control
loop had no authority at all — and an actuator with no authority cannot show
the leading-indicator behaviour that makes actuator telemetry worth collecting.

A heater-degradation fault scales delivered power **only when heating**: a
failing resistive element does not impair the chiller.

### Integration

Explicit, with sub-stepping. The stability limit on the wafer node is
$\Delta t < C_w / K_{He} \approx 1.26$ s at full helium coupling, so a single
50 ms step is already stable. The model sub-steps anyway so that a caller using
a coarser step — which time acceleration does — stays correct rather than
silently going unstable.

### Assumptions and their limits

* **Uniform temperature within each node.** The model therefore says nothing
  about centre-to-edge thermal non-uniformity. The radial non-uniformity in the
  rate model is imposed separately and is **not** derived from this.
* Constant heat capacities, linear coolant coefficient.
* Radiation only from wafer to wall, grey-body, view factor 1.

---

## 3. Mass flow controller

$$\frac{dQ}{dt} = \mathrm{clamp}\!\left(\frac{Q_{set} - Q}{\tau},\ -\dot{Q}_{max},\ +\dot{Q}_{max}\right)$$

A real MFC is a closed-loop thermal or pressure sensor plus a valve, and its
step response is dominated by exactly these two effects, so this is a fair
reduced model of the behaviour the chamber actually sees: the chamber does not
receive the commanded flow instantly.

**The calibration-drift fault is the interesting part.** It multiplies
*delivered* flow relative to *indicated* flow. That is the realistic failure:
the reported value stays at setpoint while the chamber receives something else.
The fault is therefore **invisible in the flow sensor** and visible only in
pressure and in the throttle position the pressure loop has to adopt — which is
the genuinely hard case for an anomaly detector, and the reason the fault is
modelled this way rather than as an offset on the flow reading.

---

## 4. RF generator and matching network

Forward power follows the setpoint with a first-order lag. Reflected power
models the match tuning in: after a setpoint change the reflection coefficient
starts at an untuned value (0.35) and decays exponentially to a small residual
(0.01). Delivered power is forward minus reflected, and that is what couples
into the thermal and rate models.

This is a **behavioural model of power delivery**, not an electrical model of
the match network. It does not model impedance, harmonics, or plasma ignition
transients beyond a settling time.

### A consequence worth knowing about

Because every setpoint change detunes the match by design, the reflected-power
interlock cannot be enforced during the settling transient — doing so trips
every recipe on a perfectly healthy tool. (It did exactly that in the first
version.) The interlock is therefore checked only in the `Processing` phase,
which the stabilization gate will not enter until `RfModel::is_settled()` is
true. A match that degrades *mid-step* is still caught.

---

## 5. Etch and deposition rate — PHENOMENOLOGICAL

$$R = R_{ref}
\left(\frac{P_{rf}}{P_{rf,ref}}\right)^{\alpha}
\left(\frac{F}{F_{ref}}\right)^{\beta}
\left(\frac{p}{p_{ref}}\right)^{\gamma}
\exp\!\left[-\frac{E_a}{R_g}\left(\frac{1}{T} - \frac{1}{T_{ref}}\right)\right]$$

The functional form is the one commonly used to summarize a plasma process
response: a power law in ion flux (RF power), a power law in reactant supply
(flow), an inverse power law in pressure, and an Arrhenius surface-temperature
term.

**The exponents and $R_{ref}$ are illustrative values chosen to produce
plausible output magnitudes. They are not fitted to measured data from any
process.** Treat the absolute numbers as arbitrary. Only the *structure* is
meaningful: which input moves the rate, in which direction, with what
sensitivity.

| Parameter | Value | Meaning |
|---|---|---|
| $R_{ref}$ | 500 nm/min | rate at the reference point |
| $\alpha$ | 0.80 | RF power exponent |
| $\beta$ | 0.30 | flow exponent |
| $\gamma$ | −0.20 | pressure exponent |
| $E_a$ | 1.8 × 10⁴ J/mol | a modest surface-reaction barrier |
| $T_{ref}$ | 346.15 K | **wafer** temperature at the reference point |

### The reference temperature is the wafer, not the chuck

Worth calling out, because getting it wrong biased every result in this
simulation by about 14% before the chamber tests caught it. The wafer sits
roughly 8 K above the chuck during plasma: the plasma deposits about
$0.3 \times P_{rf}$ into it and the backside helium conducts only so fast. If
$T_{ref}$ is set to the chuck setpoint (338.15 K), the Arrhenius term evaluates
to 1.16 rather than 1.0 at nominal conditions, and every simulated etch depth
comes out high. The reference is therefore defined at the **steady-state wafer
temperature the reference recipe actually produces**, which the thermal model
puts at 346.2 K and the running simulation confirms at 346.4 K.

### Radial profile — IMPOSED

$$f(u) = 1 + \big(a_2 + \kappa\,\delta_p\big) u^2 + a_4 u^4, \qquad u = r/R$$

where $\delta_p = (p - p_{ref})/p_{ref}$ is the fractional pressure deviation.

This is an **imposed shape, not a transport calculation.** It exists so that a
pressure excursion degrades measured uniformity the way it would on a real
tool, giving WaferVision and FabPredict something causally connected to find.
At the recipe pressure the profile is near flat (about 0.26% non-uniformity, so
a healthy tool meets a 2.5% spec); moving pressure away from target in either
direction makes it worse, which `pressure_excursion_degrades_uniformity`
asserts.

### Equal-area radial zones

The wafer is divided into $n$ annuli of **equal area**, so an unweighted mean
over zones is already the area-weighted mean over the wafer. Annulus $i$ spans
$r/R \in [\sqrt{i/n}, \sqrt{(i+1)/n}]$, and its representative radius is the
area-weighted mean over the annulus

$$\bar{u}_i = \frac{2}{3}\,\frac{u_{out}^3 - u_{in}^3}{u_{out}^2 - u_{in}^2}$$

rather than the midpoint, so a zone average is not biased toward its inner edge.

### Integration over a recipe step

`RateIntegrator` keeps **per-zone** accumulated thickness and integrates
$R \cdot \Delta t$ each step. This matters when a fault drifts the process
mid-step: the final uniformity then reflects the whole step rather than the
operating point at its end. `integrator_reflects_the_whole_step_not_just_its_end`
asserts that half a step at each of two operating points gives the mean of the
two, not the second one.

---

## 6. Pump health — BEHAVIOURAL

Not a structural or electromechanical model. It synthesizes the three signals a
predictive-maintenance system would actually watch on a turbomolecular pump, as
functions of a wear state $w \in [0,1]$ and the instantaneous pumping load
$\ell \in [0,1]$:

$$a_{rms} = a_0 + k_\ell \ell + k_w w^2 \qquad
\omega = \omega_0 (1 - d_\ell \ell - d_w w) \qquad
I = I_0 + i_\ell \ell + i_w w$$

The forms are chosen for the right qualitative behaviour: bearing wear raises
broadband vibration **superlinearly**, raises motor current through friction,
and pulls rotor speed slightly down.

The point of modelling it this way is that **one underlying cause moves three
correlated signals**. That is something a multivariate detector should be able
to exploit and three independent thresholds should not, which makes it a fair
test of the difference.

---

## 7. Control loops

Two PI loops with conditional-integration anti-windup:

| Loop | Actuator | Gains | Range |
|---|---|---|---|
| Pressure | throttle valve position | $k_p = -0.35$, $k_i = -0.9$ | [0, 1] |
| Temperature | ESC thermal power | $k_p = 90$, $k_i = 12$ | [−1500, 5000] W |

### Why the pressure gains are negative

Opening the throttle valve *lowers* pressure, so a positive error calls for a
smaller command. This is not a detail: an anti-windup test keyed to the **sign
of the error** is backwards for this loop and winds up precisely when it must
not. The implementation therefore tests saturation in terms of the **output**:
the integral accumulates unless doing so would push an already-saturated output
further into saturation. `anti_windup_holds_the_integral_with_negative_gains`
covers the case directly.

### Why the loops are simulated at all

Modelling these as real controllers rather than snapping the process variable
to its setpoint is what produces the single most useful property of this
simulation:

> A growing leak is absorbed by the pressure loop opening the valve. The
> **actuator** moves long before the **process variable** does. Only once the
> valve saturates does pressure itself move.

A detector watching pressure finds such a fault late; one watching valve
position finds it early. That asymmetry is real, it is what makes actuator
telemetry worth collecting on a real tool, and it only exists if the loop is
simulated. `chamber_leak_saturates_the_valve_before_pressure_moves` asserts it.

Derivative action is deliberately absent: both loops are dominated by a
first-order lag with a long time constant relative to the step, where D mainly
amplifies sensor noise. PI is the industrial default for these loops.

---

## 8. Sensor layer

Every value leaving the simulation as telemetry passes through a `Sensor`,
which adds the four effects that matter for anomaly detection:

1. **Noise** — a fixed floor plus a percent-of-reading term, because that is
   what a real gauge has.
2. **Bias** — a fixed calibration offset.
3. **Resolution** — quantization to the instrument least significant digit.
   Without this, a detector can resolve drifts far smaller than any real sensor
   could report, which makes an anomaly-detection result meaningless.
4. **Staleness** — a sensor sampled slower than the simulation step holds its
   previous value and is reported with quality `stale`.

Noise comes from a per-sensor derived stream (`fabsim::Rng::derive`), so adding
a sensor does not perturb the numbers an existing sensor sees. That keeps
regression baselines stable as the simulation grows.

### The twelve chamber sensors

| Sensor | Unit | Notes |
|---|---|---|
| `chamber_pressure` | Pa | capacitance manometer, 0.4% of reading, 1 mPa resolution |
| `throttle_valve_position` | ratio | the actuator — the early-warning signal |
| `gas_flow_total` | sccm | **indicated**, not delivered |
| `chuck_temperature` | K | 0.1 K resolution, 0.5 s sampling |
| `wafer_temperature_virtual` | K | **virtual**: a production tool does not measure this directly during processing. Published because virtual metrology is real industrial practice, and named so no one mistakes it for an instrument. |
| `esc_thermal_power` | W | signed: positive heats, negative cools |
| `rf_forward_power` | W | |
| `rf_reflected_power` | W | |
| `he_backside_pressure` | Pa | |
| `pump_vibration_rms` | m/s² | |
| `pump_rotor_speed` | rpm | |
| `pump_motor_current` | A | |

Every sensor appears on every telemetry sample, holding its last value if not
due to update, so a consumer can build a fixed-length feature vector.

### Sensor degradation and the quality flag

A `sensor_degradation` fault raises the noise and adds a drifting bias while
the true value is untouched — the case where the instrument is wrong and the
process is fine. Such a sensor reports quality `degraded`.

**That flag is simulation-side ground truth and a detector must not be given
it.** A real tool does not know its sensor has drifted. The dashboard surfaces
it for the reviewer's benefit; consumers in this repository read `value` and
`unit` only.

---

## 9. Fault injection

A fault is a scheduled, labelled perturbation of a **model parameter** — never
of a sensor reading in isolation, and never of a downstream metric directly.

That distinction is the whole point. If a "temperature drift fault" simply
added a ramp to the temperature telemetry, detecting it would prove nothing:
the detector would be finding the ramp the injector wrote. Instead the
heater-degradation fault reduces heater efficiency inside `ThermalModel`, and
everything downstream follows from the heat balance.

| Fault | Perturbs | Magnitude means | Signature |
|---|---|---|---|
| `heater_degradation` | heater efficiency | fractional loss | ESC power rises → saturates → chuck falls → etch depth low |
| `chamber_leak` | extra leak throughput | Pa·m³/s added | valve opens → saturates → pressure rises; pump-down slows |
| `mfc_calibration_drift` | delivered/indicated ratio | fractional shortfall | **nothing in the flow signal**; valve closes, pressure moves |
| `pump_bearing_wear` | wear state | wear added, 0–1 | vibration ↑, current ↑, rotor speed ↓, together |
| `match_network_degradation` | residual reflection | reflection added | reflected power ↑, delivered power ↓, forward unchanged |
| `throttle_oscillation` | valve command | position amplitude | pressure hunts at ~4 s period |
| `sensor_degradation` | one named sensor | bias in sensor units | the reading moves, the physics does not |
| `robot_slowdown` | move duration | fractional increase | throughput falls, no chamber looks unhealthy |

Severity profiles are `step`, `ramp` (linear over `ramp_s`, then held) and
`recurring` (square wave, `duty_s` out of every `period_s`).

### Ground truth stays out of the telemetry

Every fault carries a label and an activation time, written to the **run
manifest** and never into the event stream. That is what lets an evaluation
score detection latency against something the detector could not have seen.
`faults_appear_in_the_summary_manifest_and_not_in_telemetry` scans the entire
published stream and fails if a label leaks.

---

## 10. What is not modelled

Stated plainly, because a simulation is only useful if you know its edges:

* **No spatial fields.** No CFD, no plasma sheath, no species transport, no
  surface chemistry. Centre-to-edge behaviour is imposed, not computed.
* **No electrical model** of the RF match, the ESC clamping voltage, or the
  motor drives.
* **No particle generation or transport.** Defects in WaferVision are
  synthesized from the process result, not simulated as particles.
* **No chamber-wall condition memory** — no seasoning, no chamber-matching
  drift across hundreds of wafers.
* **No real recipe.** The recipes shipped under `config/` are plausible
  placeholders with illustrative setpoints.
* **No thermal non-uniformity.** Each thermal node is isothermal.
* **No gas mixture.** A single lumped flow, not per-species MFCs with a real
  mixture and its chemistry.
