#pragma once

class SpaceTime {
public:
  SpaceTime() = default;
  void setup_time(double rdshft, int nstp);
  double get_time_current() const;
  double get_time_scale() const;
  double get_redshift_current() const;
  bool at_start() const;
  bool at_end() const;
  bool at_boundary() const;
  double get_dt() const;
  void advance();
  void reverse();
  void set_backward(bool backward);
  bool begin_step(bool reverse_at_boundary);
  bool running_backward() const;
private:
  double time_at(int step) const;
  double a_start{1.0};
  int nsteps{0};
  int step{0};
  int direction{1};
};
