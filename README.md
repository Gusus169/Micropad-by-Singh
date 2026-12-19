# Singh's Hackpad
This is my first-ever project. A micropad featuring 16 keys, 2 rotary encoders, a 0.91" OLED display, and much more. 

|Singh's|Hackpad|
|-------|-------|
|<img width="1038" height="628" alt="image" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/Render_3.png" />|<img width="1038" height="628" alt="image" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/Render_2.png" />|
<img width="1038" height="628" alt="image" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/Render_1.png" />


## Features
- 16 Milky yellow Gateron Switches
- 2 rotary encoders; Used to switch Key layout and RGB modes.
- 0.91" OLED display 
- Full RGB, all decoupled by ceramic capacitors.
- SN74LVC1T45DBV Voltage-level translator, to shift RGB data lines from 3.3V to 5v
- MCP23017_SS GPIO extender, to support all the inputs.
- 1N4148W Diodes to prevent ghosting. 
- 470uF Bulk electrolytic capacitor for massive power draw due to RGB
- 6.5-degree inclined case for comfort


## Quick Summary 

This is my first-ever project on HackClub; today is roughly one year from the day I started this project in the program called BLUEPRINT. Despite it being my first-ever project, I added as many features as I could, as a simple project didn't sit right with me at all. During the assembly process, it didn't work on the first try due to a soldering issue (I learned to test the build before soldering on all the components), and dude to academic pressure, the project was abandoned for a while. 

I got back into fixing the project. I reordered all the components to another PCB, this time checking for shorts along the way. I also made some changes to the PCB manually, like pulling up the data lines for the OLED data, etc. I worked on the code (present in the repo) and redesigned the case because the switches were already soldered. Got the case printed for my high school teacher and finished the build. With it being a year since the project started and looking at the other projects I made in the meantime, it feels nice looking back to where I started.


<div align="center">   
  

|**Front Assembly**|**Back Assembly**|
|------------------|-----------------|
| <img width="686" height="705" alt="Front PCB" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/fornt_pcb_assembly.png?v=2" />|<img width="686" height="705" alt="Back PCB" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/back_pcb_assembly.png?v=2" />|


|**Top Copper Layer**|**Bottom Copper Layer**|
|--------------------|-----------------------|
| <img width="686" height="705" alt="Front Copper" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/fornt_routing.png?v=2" />|<img width="686" height="705" alt="Back Copper" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/back_routing.png?v=2" />|



</div>

## Schematic

<div align="center">   

  
<img width="686" height="705" alt="Schematic" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/schematic.png?v=2" />


</div>




## Full Assembly 

<div align="center">   
  
<img width="787" height="607" alt="Full Assembly" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/final_assembly.png?v=2" />

</div>

### Onshape link - [Link](https://cad.onshape.com/documents/9c92c5028b1ae294f2e0149a/w/3ddfe94c3647d7f87f5f94b3/e/33f986b64d9a8f1c38cdf6fb?renderMode=0&uiState=6b271706b8fd04b6dc8a7d42)



## Final Build - [Link](https://github.com/Gusus169/Micropad-by-Singh/blob/main/Build.md)

<div align="center">   

  
<img width="800" height="1000" alt="Final Build" src="https://github.com/Gusus169/Micropad-by-Singh/blob/main/assets/build_1.jpg" />


</div>


## Assembly Instructions:-

So the assembly instructions are quite simple. Solder all the components according to the PCB Files. Print all the 3D models. Insert the heat sinks. Place the assembled PCB on the bottom case; place the top case on it; screw in the screws from the bottom and enjoy the productivity.

## License

Apache License 2.0
