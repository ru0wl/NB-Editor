#pragma once

// Engineering helpers that turn real-world targets into the values RoR expects.
// All functions are pure and use SI units unless the name says otherwise.

#include <string>
#include <vector>

namespace ror::calc {

constexpr double kPi = 3.14159265358979323846;
constexpr double kGravity = 9.81;

// ------------------------------------------------------------------ suspension
// Spring rate (N/m) that gives a sprung mass the requested natural frequency.
double springRateForFrequency(double sprungMassKg, double frequencyHz);
double frequencyForSpring(double springRate, double sprungMassKg);
// Damping (Ns/m) for a damping ratio (about 0.25-0.4 is comfortable, 0.6+ is sporty).
double dampingForRatio(double springRate, double sprungMassKg, double dampingRatio);
double dampingRatioFor(double springRate, double damping, double sprungMassKg);
// A shock that sits at an angle or on a lever moves less than the wheel does.
// motionRatio = shock travel / wheel travel; the shock needs wheelRate / ratio^2.
double shockRateFromWheelRate(double wheelRate, double motionRatio);

struct ShockSuggestion {
    double wheelRate = 0.0;   // N/m at the wheel
    double spring = 0.0;      // N/m for the shock beam
    double damping = 0.0;     // Ns/m for the shock beam
    double frequencyHz = 0.0;
    double ratio = 0.0;
    double staticSag = 0.0;   // m, weight / wheel rate
};
ShockSuggestion suggestShock(double sprungMassKg, double frequencyHz, double dampingRatio, double motionRatio);

// ----------------------------------------------------------------------- beams
// k = E * A / L for a solid rod; E in Pa (steel 200e9, aluminium 70e9).
double springFromMaterial(double youngModulusPa, double diameterM, double lengthM);
// F = stress * area for a solid rod (use yield stress for deformation, tensile for breaking).
double forceFromStress(double stressPa, double diameterM);
// Force a beam must hold for a mass under an acceleration given in g, with a safety factor.
double breakForceForLoad(double massKg, double gForce, double safetyFactor);
// Elongation in meters when a force acts on a spring.
double stretchAtForce(double force, double springRate);

// -------------------------------------------------------------------- drivetrain
double wheelCircumference(double radiusM);
// Speed in km/h at an engine rpm in a gear (gear * differential = total ratio).
double speedKmh(double rpm, double gearRatio, double differential, double wheelRadiusM);
// Gear ratio that gives the speed (km/h) at an engine rpm.
double gearRatioForSpeed(double rpm, double speedKmh, double differential, double wheelRadiusM);
double powerKw(double torqueNm, double rpm);
double powerHp(double torqueNm, double rpm);

struct GearPlan {
    std::vector<double> ratios;       // forward gears, 1st first
    std::vector<double> topSpeedKmh;  // speed at max rpm in each gear
    double reverse = 0.0;
};
// Geometric spacing between the speed reached in 1st gear and the top speed.
GearPlan planGears(int gears, double maxRpm, double topSpeedKmh, double firstGearSpeedKmh,
                   double differential, double wheelRadiusM);

// Stroke of a hydro (meters) -> lengthening factor, relative to its rest length.
double hydroFactorForStroke(double strokeM, double restLengthM);

// Text with up to maxDecimals decimals and no trailing zeros.
std::string number(double value, int maxDecimals = 4);

} // namespace ror::calc
