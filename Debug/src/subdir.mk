################################################################################
# Automatically-generated file. Do not edit!
################################################################################

# Add inputs and outputs from these tool invocations to the build variables 
C_SRCS += \
../src/hal_entry.c \
../src/hal_warmstart.c \
../src/index_stubs.c \
../src/r_usb_pcdc_descriptor.c \
../src/usb_descriptor_export.c 

C_DEPS += \
./src/hal_entry.d \
./src/hal_warmstart.d \
./src/index_stubs.d \
./src/r_usb_pcdc_descriptor.d \
./src/usb_descriptor_export.d 

CREF += \
test1.cref 

OBJS += \
./src/hal_entry.o \
./src/hal_warmstart.o \
./src/index_stubs.o \
./src/r_usb_pcdc_descriptor.o \
./src/usb_descriptor_export.o 

MAP += \
test1.map 


# Each subdirectory must supply rules for building sources it contributes
src/%.o: ../src/%.c
	@echo 'Building file: $<'
	$(file > $@.in,-mcpu=cortex-m4 -mthumb -mlittle-endian -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O2 -ffunction-sections -fdata-sections -fno-strict-aliasing -fmessage-length=0 -funsigned-char -Wunused -Wuninitialized -Wall -Wextra -Wmissing-declarations -Wconversion -Wpointer-arith -Wshadow -Waggregate-return -Wno-parentheses-equality -Wfloat-equal -g3 -std=c99 -fshort-enums -fno-unroll-loops -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra_gen" -I"." -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra_cfg\\fsp_cfg\\bsp" -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra_cfg\\fsp_cfg" -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\src" -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra\\fsp\\inc" -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra\\fsp\\inc\\api" -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra\\fsp\\inc\\instances" -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra\\arm\\CMSIS_6\\CMSIS\\Core\\Include" -I"C:\\Users\\kiwamu\\e2_studio\\workspace\\test1\\ra\\fsp\\src\\r_usb_basic\\src\\driver\\inc" -D_RENESAS_RA_ -D_RA_CORE=CM4 -D_RA_ORDINAL=1 -MMD -MP -MF"$(@:%.o=%.d)" -MT"$@" -x c "$<" -c -o "$@")
	@clang --target=arm-none-eabi @"$@.in"

