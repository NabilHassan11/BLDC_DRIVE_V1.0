/* Sensorless BLDC motor control (Arduino UNO) + keyboard speed control + encoder RPM
 * Based on the simple-circuit.com Arduino DIY ESC example (free software, NO WARRANTY).
 *
 * HOW IT WORKS (overview)
 *   1. Start-up: the motor is stepped open loop with an accelerating ramp.
 *   2. Running: the analog comparator compares the floating phase's back-EMF
 *      with the virtual neutral. Each time it flips, an interrupt commutates
 *      to the next step (sensorless, closed loop on the rotor position).
 *   3. Speed is set by the PWM duty on the high-side switches, changed from
 *      the keyboard over serial (115200 baud).
 *   4. The 600 PPR encoder is counted in 4x quadrature mode (every edge of A and
 *      B = 2400 counts per revolution) and the RPM is printed 5 times per second.
 *
 * KEYBOARD
 *   Up arrow (or 'w' / '+')    -> duty up
 *   Down arrow (or 's' / '-')  -> duty down
 *   Arrow keys need a terminal that sends them (PuTTY, Tera Term, screen).
 *   The Arduino IDE Serial Monitor can only send 'w' / 's'.
 *
 * PIN MAP
 *   D11 (OC2A)  high side, phase A   (PWM from Timer2)
 *   D10 (OC1B)  high side, phase B   (PWM from Timer1)
 *   D9  (OC1A)  high side, phase C   (PWM from Timer1)
 *   D5          low side,  phase A
 *   D4          low side,  phase B
 *   D3          low side,  phase C
 *   D6  (AIN0)  virtual neutral      (comparator + input)
 *   D7  (AIN1)  phase A back-EMF     (comparator - input)
 *   A2          phase B back-EMF     (comparator - input through the ADC mux)
 *   A3          phase C back-EMF     (comparator - input through the ADC mux)
 *   D2  (INT0)   encoder channel A   (interrupt on any edge)
 *   D8  (PCINT0) encoder channel B   (interrupt on any edge)
 *   D0/D1       serial (USB)
 *   A0, A1, A4, A5, D12, D13 are unused.
 */

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------
#define PWM_MAX_DUTY      255     // highest duty allowed (255 = 100 %)
#define PWM_MIN_DUTY      25      // lowest duty allowed (about 10 %)
#define PWM_START_DUTY    40      // duty during start-up (about 16 %)
#define DUTY_STEP         5       // duty change per key press

#define ENC_PPR           600     // encoder pulses per revolution (per channel)
#define ENC_COUNTS_PER_REV (ENC_PPR * 4UL)  // 4x quadrature: every edge of A and B = 2400
#define RPM_SAMPLE_MS     200     // RPM is computed over this window (1 count = 0.125 RPM)
#define POLE_PAIRS        7       // A2212 = 14 magnets = 7 pole pairs (count the magnets to check)

// ---------------------------------------------------------------------------
// Variables
// ---------------------------------------------------------------------------
byte bldc_step = 0;               // current commutation step, 0..5
byte motor_speed;                 // current PWM duty, 0..255
unsigned int i;                   // counter shared by the start-up ramp and the ISR debounce
byte keyState = 0;                // keyboard parser state: 0 idle, 1 got ESC, 2 got ESC [

volatile long pulseCount = 0;     // encoder counts, changed inside an ISR (so volatile)
volatile unsigned long commCount = 0;  // sensorless commutations (one per comparator interrupt)
unsigned long lastCommCount = 0;       // commCount at the previous RPM calculation
volatile uint8_t prevState = 0;   // previous encoder state: bit0 = A, bit1 = B

// Quadrature state table: index = (previous state << 2) | current state.
// A valid step gives +1 or -1; no change, or a skipped (invalid) transition, gives 0.
// If the RPM sign is opposite to what you expect, flip every sign (or swap the A and B wires).
static const int8_t QEM[16] = {
   0, -1,  1,  0,
   1,  0,  0, -1,
  -1,  0,  0,  1,
   0,  1, -1,  0
};
unsigned long lastRpmTime = 0;    // time of the previous RPM calculation (ms)
long lastCount = 0;               // pulseCount at the previous RPM calculation

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
void setup() {
  DDRD  |= 0x38;           // 0b00111000: D3, D4, D5 become outputs (the three low-side gates)
  PORTD  = 0x00;           // all port D pins low: low sides OFF, pull-ups off (D2 pull-up set below)
  DDRB  |= 0x0E;           // 0b00001110: D9, D10, D11 become outputs (the three high-side gates)
  PORTB  = 0x31;           // 0b00110001: D8 pull-up ON (encoder B), D12/D13 pull-ups ON (unused),
                           // D9..D11 low so the high sides start OFF

  // Timer1 (drives D9 and D10): clock = 16 MHz / 1 (no prescaler)
  TCCR1A = 0;              // no PWM output connected yet
  TCCR1B = 0x01;           // CS10 = 1: no prescaling
  // Timer2 (drives D11): clock = 16 MHz / 1 (no prescaler)
  TCCR2A = 0;              // no PWM output connected yet
  TCCR2B = 0x01;           // CS20 = 1: no prescaling

  // Analog comparator control/status register
  //   bit7 ACD=0 comparator ON | bit6 ACBG=0 + input is AIN0 (D6) | bit5 ACO output (read only)
  //   bit4 ACI=1 writing 1 clears the pending flag | bit3 ACIE=0 interrupt OFF | bits1:0 edge select
  ACSR   = 0x10;

  Serial.begin(115200);    // keyboard input and RPM output (A0/A1 are free now)

  // Encoder (4x quadrature): channel A on D2, channel B on D8, interrupt on EVERY edge of both.
  // The interrupts are set up with registers (not attachInterrupt) so the ISRs stay short.
  pinMode(2, INPUT_PULLUP);                                       // channel A with pull-up
  pinMode(8, INPUT_PULLUP);                                       // channel B with pull-up
  prevState = ((PIND >> 2) & 0x01) | ((PINB & 0x01) << 1);        // starting A/B state

  EICRA = (EICRA & ~0x03) | 0x01;   // ISC01:ISC00 = 01: INT0 (D2) fires on any logical change
  EIFR  = 0x01;                     // clear a pending INT0 flag
  EIMSK |= 0x01;                    // enable INT0

  PCMSK0 |= (1 << PCINT0);          // pin-change mask: only PCINT0 (D8 = PB0)
  PCIFR  |= (1 << PCIF0);           // clear a pending pin-change flag
  PCICR  |= (1 << PCIE0);           // enable pin-change interrupts for the D8..D13 group
}

// ---------------------------------------------------------------------------
// Encoder interrupts (4x quadrature): every edge of A or B updates the count
// ---------------------------------------------------------------------------
// Read both channels, look up the step in the table, remember the new state.
// D2 = PD2 (bit 2 of PIND), D8 = PB0 (bit 0 of PINB), read straight from the ports for speed.
static inline void encoderUpdate() {
  uint8_t curr = ((PIND >> 2) & 0x01) | ((PINB & 0x01) << 1);   // bit0 = A, bit1 = B
  pulseCount += QEM[(prevState << 2) | curr];
  prevState = curr;
}

// Channel A changed (INT0). Note: attachInterrupt() must NOT be used anywhere in this
// sketch, otherwise the core's own INT0 handler clashes with this one at link time.
ISR(INT0_vect) {
  encoderUpdate();
}

// Channel B changed (pin-change interrupt; only D8 is enabled in PCMSK0)
ISR(PCINT0_vect) {
  encoderUpdate();
}

// ---------------------------------------------------------------------------
// Analog comparator ISR: a zero crossing of the floating phase was detected
// ---------------------------------------------------------------------------
ISR (ANALOG_COMP_vect) {
  // BEMF debounce: wait until the comparator output (ACSR bit 5, ACO) holds the
  // expected level for 10 loop passes. bldc_step already points to the NEXT step
  // here, so odd = we just saw a rising comparator output, even = a falling one.
  // "i -= 1" cancels the "i++" so the count only advances while the level is right.
  for(i = 0; i < 10; i++) {
    if(bldc_step & 1){
      if(!(ACSR & 0x20)) i -= 1;     // odd step: output must be 1
    }
    else {
      if((ACSR & 0x20))  i -= 1;     // even step: output must be 0
    }
  }
  bldc_move();             // apply the next commutation step now
  commCount++;             // count this commutation (used for the Comm RPM cross-check)
  bldc_step++;             // move the step counter on
  bldc_step %= 6;          // wrap 0..5
}

// ---------------------------------------------------------------------------
// Commutation: apply one step and arm the comparator for the next floating phase
// ---------------------------------------------------------------------------
void bldc_move(){
  switch(bldc_step){
    case 0:
      AH_BL();                 // A high (PWM), B low, C floating
      BEMF_C_RISING();         // watch phase C, interrupt on comparator output rising
      break;
    case 1:
      AH_CL();                 // A high (PWM), C low, B floating
      BEMF_B_FALLING();        // watch phase B, comparator output falling
      break;
    case 2:
      BH_CL();                 // B high (PWM), C low, A floating
      BEMF_A_RISING();         // watch phase A, comparator output rising
      break;
    case 3:
      BH_AL();                 // B high (PWM), A low, C floating
      BEMF_C_FALLING();
      break;
    case 4:
      CH_AL();                 // C high (PWM), A low, B floating
      BEMF_B_RISING();
      break;
    case 5:
      CH_BL();                 // C high (PWM), B low, A floating
      BEMF_A_FALLING();
      break;
  }
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
void loop() {
  SET_PWM_DUTY(PWM_START_DUTY);    // start-up duty
  i = 6000;                        // first step lasts 6000 us
  // Open-loop start-up ramp: steps get shorter every time, so the rotor can follow
  while(i > 1500) {                // stop the ramp at 1500 us per step (about 950 rpm on 7 pole pairs)
    delayMicroseconds(i);          // wait this step's duration
    bldc_move();                   // apply the step
    bldc_step++;                   // next step
    bldc_step %= 6;                // wrap 0..5
    i = i - 20;                    // 20 us shorter each time (about 225 steps, ~0.85 s)
  }
  motor_speed = PWM_START_DUTY;    // remember the current duty
  ACSR |= 0x08;                    // ACIE = 1: enable the comparator interrupt (sensorless takes over)

  Serial.println(F("Up/Down arrows (or w/s) change the speed"));

  noInterrupts();
  lastCount = pulseCount;          // start the RPM measurement from here
  lastCommCount = commCount;
  interrupts();
  lastRpmTime = millis();

  while(1) {                       // never returns: start-up runs once per reset
    while(Serial.available()) {    // process every received key
      handle_key(Serial.read());
    }
    report_rpm();                  // print the RPM every RPM_SAMPLE_MS
  }
}

// ---------------------------------------------------------------------------
// RPM calculation and print
// ---------------------------------------------------------------------------
void report_rpm() {
  unsigned long now = millis();
  if (now - lastRpmTime >= RPM_SAMPLE_MS) {
    noInterrupts();                // copy the 32-bit counter without it changing mid-read
    long c = pulseCount;
    unsigned long cc = commCount;
    interrupts();

    unsigned long dt = now - lastRpmTime;     // real elapsed time in ms
    long delta = c - lastCount;               // counts since the last calculation

    // revolutions = delta / ENC_COUNTS_PER_REV (2400) ; minutes = dt / 60000
    float rpm = (delta * 60000.0f) / ((float)ENC_COUNTS_PER_REV * dt);

    Serial.print(F("Duty: "));
    Serial.print(motor_speed);
    // Mechanical RPM implied by the commutation rate: 6 steps per electrical revolution,
    // POLE_PAIRS electrical revolutions per mechanical revolution
    float commRpm = ((cc - lastCommCount) * 60000.0f) / (6.0f * POLE_PAIRS * dt);

    Serial.print(F("  Enc RPM: "));
    Serial.print(rpm, 1);
    Serial.print(F("  Comm RPM: "));
    Serial.println(commRpm, 1);

    lastCount = c;
    lastCommCount = cc;
    lastRpmTime = now;
  }
}

// ---------------------------------------------------------------------------
// Keyboard: arrow keys arrive as ESC [ A (up) and ESC [ B (down)
// ---------------------------------------------------------------------------
void handle_key(int c) {
  switch (keyState) {
    case 0:                                        // idle
      if (c == 0x1B)                              keyState = 1;   // ESC: start of an arrow key
      else if (c == 'w' || c == 'W' || c == '+')  change_speed(+DUTY_STEP);
      else if (c == 's' || c == 'S' || c == '-')  change_speed(-DUTY_STEP);
      break;
    case 1:                                        // got ESC
      keyState = (c == '[' || c == 'O') ? 2 : 0;  // expect '[' (or 'O' in application mode)
      break;
    case 2:                                        // got ESC [
      if (c == 'A')      change_speed(+DUTY_STEP); // up arrow
      else if (c == 'B') change_speed(-DUTY_STEP); // down arrow
      keyState = 0;                                // sequence finished
      break;
  }
}

void change_speed(int delta) {
  int d = (int)motor_speed + delta;                // int so 255 + 5 does not overflow a byte
  if (d > PWM_MAX_DUTY) d = PWM_MAX_DUTY;          // clamp to the limits
  if (d < PWM_MIN_DUTY) d = PWM_MIN_DUTY;
  motor_speed = d;
  SET_PWM_DUTY(motor_speed);                       // the new duty shows up in the next RPM line
}

// ---------------------------------------------------------------------------
// Comparator setup: which phase to watch and on which output edge to interrupt
//   ACSR bits 1:0 (ACIS): 10 = falling edge, 11 = rising edge of the comparator output
//   Comparator output = 1 when neutral (+) is above the watched phase (-)
// ---------------------------------------------------------------------------
void BEMF_A_RISING(){
  ADCSRB = (0 << ACME);    // ACME = 0: the - input is the fixed pin AIN1 (D7, phase A)
  ACSR |= 0x03;            // ACIS = 11: interrupt on rising edge
}
void BEMF_A_FALLING(){
  ADCSRB = (0 << ACME);    // - input = AIN1 (D7, phase A)
  ACSR &= ~0x01;           // ACIS = 10: interrupt on falling edge
}
void BEMF_B_RISING(){
  ADCSRA = (0 << ADEN);    // ADC off (required so the comparator can use the ADC mux)
  ADCSRB = (1 << ACME);    // ACME = 1: the - input comes from the ADC multiplexer
  ADMUX = 2;               // mux channel 2 = A2 (phase B)
  ACSR |= 0x03;            // rising edge
}
void BEMF_B_FALLING(){
  ADCSRA = (0 << ADEN);
  ADCSRB = (1 << ACME);
  ADMUX = 2;               // A2 (phase B)
  ACSR &= ~0x01;           // falling edge
}
void BEMF_C_RISING(){
  ADCSRA = (0 << ADEN);
  ADCSRB = (1 << ACME);
  ADMUX = 3;               // mux channel 3 = A3 (phase C)
  ACSR |= 0x03;            // rising edge
}
void BEMF_C_FALLING(){
  ADCSRA = (0 << ADEN);
  ADCSRB = (1 << ACME);
  ADMUX = 3;               // A3 (phase C)
  ACSR &= ~0x01;           // falling edge
}

// ---------------------------------------------------------------------------
// Power stage steps: one low side ON, one high side PWM, the third phase floats.
//   PORTD bits: 0x08 = D3 (C low), 0x10 = D4 (B low), 0x20 = D5 (A low)
//   TCCR1A = 0x81 -> OC1A (D9)  PWM | 0x21 -> OC1B (D10) PWM | 0 -> both disconnected
//   TCCR2A = 0x81 -> OC2A (D11) PWM | 0 -> disconnected
//   (0x81 / 0x21 = non-inverting output + phase-correct 8-bit PWM, about 31 kHz)
//   A disconnected PWM pin falls back to its PORTB value, which is low.
// ---------------------------------------------------------------------------
void AH_BL(){
  PORTD &= ~0x28;         // turn off the low sides of C and A
  PORTD |=  0x10;         // turn on the low side of B
  TCCR1A =  0;            // D9 and D10 PWM off
  TCCR2A =  0x81;         // D11 (A high side) PWM on
}
void AH_CL(){
  PORTD &= ~0x30;         // turn off the low sides of B and A
  PORTD |=  0x08;         // turn on the low side of C
  TCCR1A =  0;
  TCCR2A =  0x81;         // D11 (A high side) PWM on
}
void BH_CL(){
  PORTD &= ~0x30;         // low sides of B and A off
  PORTD |=  0x08;         // low side of C on
  TCCR2A =  0;            // D11 PWM off
  TCCR1A =  0x21;         // D10 (B high side) PWM on
}
void BH_AL(){
  PORTD &= ~0x18;         // low sides of C and B off
  PORTD |=  0x20;         // low side of A on
  TCCR2A =  0;
  TCCR1A =  0x21;         // D10 (B high side) PWM on
}
void CH_AL(){
  PORTD &= ~0x18;         // low sides of C and B off
  PORTD |=  0x20;         // low side of A on
  TCCR2A =  0;
  TCCR1A =  0x81;         // D9 (C high side) PWM on
}
void CH_BL(){
  PORTD &= ~0x28;         // low sides of C and A off
  PORTD |=  0x10;         // low side of B on
  TCCR2A =  0;
  TCCR1A =  0x81;         // D9 (C high side) PWM on
}

// ---------------------------------------------------------------------------
// PWM duty: the three outputs share the same duty (only one is connected at a time)
// ---------------------------------------------------------------------------
void SET_PWM_DUTY(byte duty){
  if(duty < PWM_MIN_DUTY)
    duty  = PWM_MIN_DUTY;
  if(duty > PWM_MAX_DUTY)
    duty  = PWM_MAX_DUTY;
  OCR1A  = duty;                   // D9  duty
  OCR1B  = duty;                   // D10 duty
  OCR2A  = duty;                   // D11 duty
}