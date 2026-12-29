package com.fw3.lab;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyEvent;
import java.net.*;
import java.io.*;
import android.view.MotionEvent;
import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.lang.reflect.Method;
import java.util.StringTokenizer;

// Android 15 binding for the FW3 AVD shell. No service, overlay or permission
// grants. The shell process exits when the host closes the input pipe.
public final class Wheel {
    // PackageManager resolves adaptive icons and localized labels in the guest.
    private static void catalog() throws Exception {
        android.os.Looper.prepareMainLooper();
        Class<?> thread=Class.forName("android.app.ActivityThread");
        Object main=thread.getMethod("systemMain").invoke(null);
        android.content.Context context=(android.content.Context)thread.getMethod("getSystemContext").invoke(main);
        android.content.pm.PackageManager pm=context.getPackageManager();
        android.content.Intent intent=new android.content.Intent(android.content.Intent.ACTION_MAIN)
            .addCategory(android.content.Intent.CATEGORY_LAUNCHER);
        java.util.Set<String> seen=new java.util.HashSet<>();
        for(android.content.pm.ResolveInfo info:pm.queryIntentActivities(intent,0)){
            android.content.pm.ApplicationInfo app=info.activityInfo.applicationInfo;
            if((app.flags&android.content.pm.ApplicationInfo.FLAG_SYSTEM)!=0||
               !info.activityInfo.exported||app.packageName.equals("com.fw3.home")||!seen.add(app.packageName))continue;
            String label=app.packageName,icon="-";
            try {
                label=info.loadLabel(pm).toString().replaceAll("[\\p{Cntrl}]"," ").trim();
                android.graphics.drawable.Drawable drawable=info.loadIcon(pm);
                android.graphics.Bitmap bitmap=android.graphics.Bitmap.createBitmap(128,128,android.graphics.Bitmap.Config.ARGB_8888);
                drawable.setBounds(0,0,128,128);
                drawable.draw(new android.graphics.Canvas(bitmap));
                ByteArrayOutputStream png=new ByteArrayOutputStream();
                if(bitmap.compress(android.graphics.Bitmap.CompressFormat.PNG,100,png))
                    icon=android.util.Base64.encodeToString(png.toByteArray(),android.util.Base64.NO_WRAP);
            }catch(RuntimeException ignored){}
            System.out.println(app.packageName+"\t"+label+"\t"+icon);
        }
        System.out.println(":complete");
    }
    public static void main(String[] args) throws Exception {
        if(args.length==1&&"catalog".equals(args[0])){catalog();return;}
        Class<?> api=Class.forName("android.hardware.input.InputManagerGlobal");
        Object input=api.getMethod("getInstance").invoke(null);
        Method inject=api.getMethod("injectInputEvent",InputEvent.class,int.class);
        BufferedReader pipe=new BufferedReader(new InputStreamReader(System.in));
        System.out.println("wheel-ready");
        for(String line;(line=pipe.readLine())!=null;){
            if(line.startsWith("connect ")){
                String[] setup=line.split(" ");
                Thread direct=new Thread(()->{
                    for(int attempt=0;attempt<40;attempt++){
                        try(Socket socket=new Socket()){
                            socket.connect(new InetSocketAddress("10.0.2.2",Integer.parseInt(setup[1])),600);
                            socket.setTcpNoDelay(true);
                            DataOutputStream out=new DataOutputStream(socket.getOutputStream());
                            socket.setSoTimeout(1000);
                            out.writeBytes(setup[2].substring(0,24));
                            byte[] reply=new byte[24];
                            new DataInputStream(socket.getInputStream()).readFully(reply);
                            if(!setup[2].substring(24).equals(new String(reply,"US-ASCII")))return;
                            socket.setSoTimeout(0);
                            BufferedReader in=new BufferedReader(new InputStreamReader(socket.getInputStream()));
                            for(String cmd;(cmd=in.readLine())!=null;){
                                out.writeByte(dispatch(input,inject,cmd,0)?1:0);
                            }
                            return;
                        }catch(Exception e){
                            try{Thread.sleep(400);}catch(InterruptedException stop){return;}
                        }
                    }
                },"FW3 direct");
                direct.setDaemon(true);
                direct.start();
            }else System.out.println(dispatch(input,inject,line,args.length==0?0:2)?"ack":"ack-failed");
        }
    }
    private static boolean dispatch(Object input,Method inject,String line,int mode) throws Exception {
        int key=0;
        switch(line){
            case "key left":key=KeyEvent.KEYCODE_DPAD_LEFT;break;
            case "key right":key=KeyEvent.KEYCODE_DPAD_RIGHT;break;
            case "key up":key=KeyEvent.KEYCODE_DPAD_UP;break;
            case "key down":key=KeyEvent.KEYCODE_DPAD_DOWN;break;
            case "key enter":key=KeyEvent.KEYCODE_ENTER;break;
            case "key tab":key=KeyEvent.KEYCODE_TAB;break;
            case "key esc":key=KeyEvent.KEYCODE_ESCAPE;break;
            case "key space":key=KeyEvent.KEYCODE_SPACE;break;
            case "key pgup":key=KeyEvent.KEYCODE_PAGE_UP;break;
            case "key pgdn":key=KeyEvent.KEYCODE_PAGE_DOWN;break;
            case "key backspace":key=KeyEvent.KEYCODE_DEL;break;
            case "home":key=KeyEvent.KEYCODE_HOME;break;
            case "back":key=KeyEvent.KEYCODE_BACK;break;
            case "mute":key=KeyEvent.KEYCODE_VOLUME_MUTE;break;
            case "louder":key=KeyEvent.KEYCODE_VOLUME_UP;break;
            case "quieter":key=KeyEvent.KEYCODE_VOLUME_DOWN;break;
            case "apps":
                return new ProcessBuilder("/system/bin/am","start","-f","0x10008000","-n","com.fw3.home/.Picker").start().waitFor()==0;
        }
        if(key!=0){
            long t=SystemClock.uptimeMillis();
            boolean down=(Boolean)inject.invoke(input,new KeyEvent(t,t,KeyEvent.ACTION_DOWN,key,0),0);
            boolean up=(Boolean)inject.invoke(input,new KeyEvent(t,t,KeyEvent.ACTION_UP,key,0),0);
            return down&&up;
        }
        MotionEvent.PointerProperties prop=new MotionEvent.PointerProperties();
        prop.id=0;
        prop.toolType=MotionEvent.TOOL_TYPE_MOUSE;
        MotionEvent.PointerCoords coord=new MotionEvent.PointerCoords();
        MotionEvent.PointerProperties[] properties={prop};
        MotionEvent.PointerCoords[] coordinates={coord};
        StringTokenizer fields=new StringTokenizer(line);
        if(fields.countTokens()!=3)return false;
        coord.x=Integer.parseInt(fields.nextToken());
        coord.y=Integer.parseInt(fields.nextToken());
        coord.setAxisValue(MotionEvent.AXIS_VSCROLL,Float.parseFloat(fields.nextToken()));
        long time=SystemClock.uptimeMillis();
        MotionEvent event=MotionEvent.obtain(time,time,MotionEvent.ACTION_SCROLL,1,
            properties,coordinates,0,0,1,1,0,0,InputDevice.SOURCE_MOUSE,0);
        boolean ok=(Boolean)inject.invoke(input,event,mode);
        event.recycle();
        return ok;
    }
}
