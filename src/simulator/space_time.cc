#include "space_time.hh"
#include <cmath>

void SpaceTime::setup_time(double rdshft, int nstp) {
  this->a_start = 1.0 / (rdshft + 1.0);
  this->nsteps = nstp;
  this->step = 0;
  this->direction = 1;
}

double SpaceTime::time_at(int k) const {
  if (k >= this->nsteps) return 0.0;
  const double s = static_cast<double>(k) / this->nsteps;
  return std::log(this->a_start + (1.0 - this->a_start) * s);
}

double SpaceTime::get_time_current() const { return this->time_at(this->step); }
double SpaceTime::get_time_scale() const { return std::exp(this->get_time_current()); }
double SpaceTime::get_redshift_current() const { return 1.0 / this->get_time_scale() - 1.0; }

bool SpaceTime::at_start() const { return this->step <= 0; }
bool SpaceTime::at_end() const { return this->step >= this->nsteps; }
bool SpaceTime::at_boundary() const { return this->running_backward() ? this->at_start() : this->at_end(); }

double SpaceTime::get_dt() const {
  return this->time_at(this->step + this->direction) - this->time_at(this->step);
}

void SpaceTime::advance() { this->step += this->direction; }
void SpaceTime::reverse() { this->direction = -this->direction; }
bool SpaceTime::running_backward() const { return this->direction < 0; }

void SpaceTime::set_backward(bool backward) { this->direction = backward ? -1 : 1; }

bool SpaceTime::begin_step(bool reverse_at_boundary) {
  if (!this->at_boundary()) return true;
  if (!reverse_at_boundary) return false;
  this->reverse();
  return !this->at_boundary();
}
