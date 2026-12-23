#include "contracts.h"

#include <math.h>

float cos_derivative(float a, float dx){
    double x = a;
    double step = dx;
    return (float)((cos(x + step) - cos(x - step)) / (2.0 * step));
}

float area(float a, float b){
    return (float)(0.5 * a * b);
}
