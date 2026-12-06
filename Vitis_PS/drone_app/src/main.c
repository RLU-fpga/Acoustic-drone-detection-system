#include <math.h>
#include <stdio.h>
#include "xil_printf.h"
#include "xil_io.h"
#include "sleep.h"

#define DRONE_BASE_ADDR 0x40000000U
#define REG_STATUS_OFFSET 0x00U
#define REG_MAGIC_OFFSET 0x04U

#define BOX_SIZE 37.0f
#define BOX_HEIGHT 25.0f
#define CENTER_MEMORY 4

// Drone system is setup in a pyramid shape.
// Microphones go in a clock wise. First microphone is bottom left.
// azimuth is being calculated everytime PL calculates new values for correlation
// PS checks if the numbers are fresh if the new frame_counter value has arrived.
// PS is being run without interupters. Lack of time.


// Azimuth and Vertical is calculated as such.
// First "golden" microphone checks all microphones by multiplyin its 5th memory value with every other microhpone memory.
// When the calculations are completed. FPGA stores the best ID "Winner" memory number value 0-8.
// Then FPGA flips frame_counter by 1, so PS understands its a fresh value to be calculated.
// Information is being read from the FPGA through #define DRONE_BASE_ADDR 0x40000000U Value assigned by vivado magic.

// When the comunication begins ARM first checks if magic value 0x1234ABCD is TRUE than continues to check for new data.

// When Calculating azimuth and vertical we use basic trigonometry.
// If two left microhpones get sound earlier than two right microphones based on 0th microhpone
// Then the sound comes from left. (b1 + b2) - (b3 + b4) returns a positive number
// If sound comes from up (b2 + b3) - (b1 + b4) returns a positive number
// Height is calculated by - (b1 + b2 + b3 + b4).
// Because all the microphones are being checked based on mic0 it means if the drones is straight up from mic0
// all values will be -1 -1 -1 -1 or -4 -4 -4 -4 and it will return 4 or 16 value.
// Thats how we know its height.

// the degrees are calculated based on arc tangent2.
// atan2f lets a value to have both positive and negative radian number. f lets the SoC fpu work which is really fast
// height requires the dimensions of box or your case which you mount microphones on.




int main(){

    u8 last_frame = 0x0;

    s8 b1 = 0;
    s8 b2 = 0;
    s8 b3 = 0;
    s8 b4 = 0;
    
    s8 X_cordinates = 0;
    s8 Y_cordinates = 0;
    s8 Z_cordinates = 0;

    float azimuth = 0;
    
    float Vertical = 0;
    float Z_normalized = 0;
    float XY_normalized = 0;
    
    float radtodeg = 180 / M_PI;

    s16 Sazimuth = 0;
    s16 Svertical = 0;
    
    

    

    u32 magic = Xil_In32(DRONE_BASE_ADDR + REG_MAGIC_OFFSET);
    xil_printf("Magic register (0x04): 0x%08X", magic);

    if (magic == 0x1234ABCD){
        xil_printf("\r\nAXI-WORKS!\r\n");
    } else {
        xil_printf("AXI-DONT_WORK!\r\n");
    }
    
    while (1) {

        u32 status = Xil_In32(DRONE_BASE_ADDR + REG_STATUS_OFFSET);
        
        u32 id1 = (status >> 0) & 0xF;
        u32 id2 = (status >> 4) & 0xF;
        u32 id3 = (status >> 8) & 0xF;
        u32 id4 = (status >> 12) & 0xF;

        u32 drone = (status >> 20) & 0x1;
        
        u32 frame_counter = (status >> 21) & 0x3;


        if (last_frame != frame_counter){

            last_frame = frame_counter;
            

            b1 = id1 - CENTER_MEMORY;
            b2 = id2 - CENTER_MEMORY;
            b3 = id3 - CENTER_MEMORY;
            b4 = id4 - CENTER_MEMORY;

            
            X_cordinates = (b1 + b2) - (b3 + b4);
            Y_cordinates = (b2 + b3) - (b1 + b4);
            Z_cordinates = - (b1 + b2 + b3 + b4);

            azimuth = atan2f(Y_cordinates, X_cordinates) * radtodeg;

            Z_normalized = Z_cordinates / BOX_HEIGHT;
            XY_normalized = sqrtf(X_cordinates * X_cordinates + Y_cordinates * Y_cordinates) / (BOX_SIZE / 2.0f);

            Vertical = atan2f(Z_normalized, XY_normalized) * radtodeg;

            Sazimuth = (s16)azimuth;
            Svertical = (s16)Vertical;

            xil_printf("DRONE: %u | AZIMUTH: %d | VERTICAL: %d\r\n", drone, Sazimuth, Svertical);


            

            
            
        }
       

        usleep(150);
    }

    
};