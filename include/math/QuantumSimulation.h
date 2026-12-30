#pragma once

#include "utils/QuantumTypes.h"

/**
 * @class QuantumSimulation
 * @brief Pure mathematical engine for hydrogen-like orbital probability.
 *
 * This class owns no OpenGL or UI state. Keeping it pure makes the expensive
 * density scan easy to run from a background thread.
 */
class QuantumSimulation {
public:
    /**
     * @brief Computes the probability density at a point in spherical coordinates.
     * @param r Radial distance from the nucleus
     * @param theta Polar angle measured from the scene's Y axis
     * @param phi Azimuthal angle around the Y axis
     * @param state Current quantum numbers (n, l, m)
     * @return Probability density value
     */
    static float computeProbability(float r, float theta, float phi, const QuantumState &state);

    // Signed amplitude before applying the azimuthal factor; equivalently,
    // the complex orbital evaluated on the phi = 0 meridian.
    static float computeMeridianAmplitude(float r, float theta, const QuantumState &state);

private:
    // Polar amplitude of the spherical harmonic, without its azimuthal factor.
    static float sphericalHarmonicMeridian(int l, int m, float theta);

    /**
     * @brief Computes the associated Legendre polynomial P_l^m(x).
     */
    static float associatedLegendre(int l, int m, float x);

    /**
     * @brief Computes the associated Laguerre polynomial L_k^alpha(x).
     */
    static float associatedLaguerre(int k, int alpha, float x);

};
