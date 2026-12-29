package com.fw3.home;

import android.app.Activity;
import android.content.pm.*;
import android.view.*;
import android.widget.*;
import android.text.*;
import java.util.*;

public final class Picker extends Activity implements TextWatcher {
    static { System.loadLibrary("home"); }
    private native int select(String[] labels,String query,int[] rows,int index,int action);
    private final Map<String,android.graphics.Bitmap> previews=new HashMap<>();
    private int tileHeight,baseHeight;
    public static final class Pipe extends android.content.ContentProvider {
        private static volatile Picker active;
        @Override public boolean onCreate(){return true;}
        @Override public String getType(android.net.Uri u){return null;}
        @Override public android.database.Cursor query(android.net.Uri u,String[] p,String s,String[] a,String o){return null;}
        @Override public android.net.Uri insert(android.net.Uri u,android.content.ContentValues v){return null;}
        @Override public int update(android.net.Uri u,android.content.ContentValues v,String s,String[] a){return 0;}
        @Override public int delete(android.net.Uri u,String s,String[] a){return 0;}
        @Override public android.os.ParcelFileDescriptor openFile(android.net.Uri u,String mode) throws java.io.FileNotFoundException {
            Picker owner=active;
            if(android.os.Binder.getCallingUid()!=2000||owner==null||!mode.startsWith("w")||
                u.getLastPathSegment()==null||!u.getLastPathSegment().equals(owner.getIntent().getStringExtra("channel")))
                throw new java.io.FileNotFoundException();
            try{
                android.os.ParcelFileDescriptor[] ends=android.os.ParcelFileDescriptor.createPipe();
                owner.receive(ends[0]);
                return ends[1];
            }catch(java.io.IOException e){throw new java.io.FileNotFoundException();}
        }
    }
    private void receive(android.os.ParcelFileDescriptor handle){
        new Thread(()->{
            try(java.io.DataInputStream in=new java.io.DataInputStream(new android.os.ParcelFileDescriptor.AutoCloseInputStream(handle))){
                    while(true){
                        String id=Integer.toString(in.readInt());
                        int length=in.readInt();
                        if(length<=0||length>2000000||!tasks.contains(id))break;
                        byte[] data=new byte[length];
                        in.readFully(data);
                        android.graphics.Bitmap image=android.graphics.BitmapFactory.decodeByteArray(data,0,length);
                        if(image!=null)runOnUiThread(()->{
                            if(isDestroyed()||isFinishing())return;
                            previews.put(id,image);
                            View frame=grid.findViewWithTag(id);
                            if(frame!=null)preview((ImageView)frame,image);
                        });
                    }
                }catch(java.io.IOException ignored){}
        },"FW3 previews").start();
    }
    private void preview(ImageView view,android.graphics.Bitmap image){
        view.setImageBitmap(image);
        view.setScaleType(ImageView.ScaleType.FIT_CENTER);
        view.setLayoutParams(new FrameLayout.LayoutParams(-1,tileHeight-dp(47)));
        view.setPadding(dp(4),dp(4),dp(4),0);
    }
    private LauncherApps launcher;
    private final ArrayList<LauncherActivityInfo> apps=new ArrayList<>();
    private final ArrayList<String> tasks=new ArrayList<>();
    private String[] labels;
    private int[] rows;
    private int index,count;
    private boolean recent;
    private LinearLayout sheet;
    private GridLayout grid;
    private EditText search;
    private TextView counter,page,empty;

    private int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    private TextView text(String label,int size,int color){
        TextView t=new TextView(this);
        t.setText(label);
        t.setTextSize(size);
        t.setTextColor(color);
        t.setGravity(Gravity.CENTER);
        return t;
    }
    private TextView button(String symbol,String hint,View.OnClickListener click){
        TextView t=text(symbol,21,0xffebf5ff);
        t.setBackgroundResource(R.drawable.dismiss);
        t.setOnClickListener(click);
        t.setContentDescription(hint);
        t.setTooltipText(hint);
        t.setFocusable(true);
        t.setPointerIcon(PointerIcon.getSystemIcon(this,PointerIcon.TYPE_HAND));
        return t;
    }
    private LinearLayout line(int height){
        LinearLayout line=new LinearLayout(this);
        line.setGravity(Gravity.CENTER_VERTICAL);
        sheet.addView(line,-1,dp(height));
        return line;
    }
    @Override public void onWindowFocusChanged(boolean focus){
        super.onWindowFocusChanged(focus);
        if(focus){
            WindowInsetsController bars=getWindow().getInsetsController();
            bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            bars.hide(WindowInsets.Type.systemBars());
        }
    }
    @Override protected void onCreate(android.os.Bundle state){
        super.onCreate(state);
        launcher=getSystemService(LauncherApps.class);
        List<LauncherActivityInfo> all=launcher.getActivityList(null,android.os.Process.myUserHandle());
        String data=getIntent().getStringExtra("rows");
        recent=data!=null;
        if(recent){
            registerReceiver(closed,new android.content.IntentFilter("com.fw3.home.CLOSED"),
                android.Manifest.permission.DUMP,null,RECEIVER_EXPORTED);
            for(String pair:data.split(",")){
                int colon=pair.indexOf(':');
                if(colon<1)continue;
                for(LauncherActivityInfo a:all)
                    if(a.getComponentName().getPackageName().equals(pair.substring(colon+1))){
                        apps.add(a);
                        tasks.add(pair.substring(0,colon));
                        break;
                    }
            }
        }else apps.addAll(all);
        labels=new String[apps.size()];
        rows=new int[apps.size()];
        for(int i=0;i<labels.length;i++){
            LauncherActivityInfo a=apps.get(i);
            labels[i]=(a.getLabel()+" "+a.getComponentName().getPackageName()).toLowerCase(Locale.ROOT);
        }
        FrameLayout shade=new FrameLayout(this);
        shade.setBackgroundColor(0xff080f18);
        shade.setOnClickListener(v->finish());
        ScrollView scroll=new ScrollView(this);
        android.util.DisplayMetrics metrics=getResources().getDisplayMetrics();
        int width=Math.min((int)(metrics.widthPixels*.87f),Math.min(dp(1240),(int)(metrics.heightPixels*1.28f)));
        baseHeight=Math.max(dp(136),Math.min((int)(metrics.heightPixels*.92f-dp(194))/2,
            recent?(width-dp(48))*9/32+dp(47):dp(240)));
        if(!recent)width=Math.min(width,dp(886));
        shade.addView(scroll,new FrameLayout.LayoutParams(width,-2,Gravity.CENTER));
        sheet=new LinearLayout(this);
        sheet.setOrientation(LinearLayout.VERTICAL);
        sheet.setBackgroundResource(R.drawable.panel);
        sheet.setPadding(dp(14),dp(14),dp(14),dp(14));
        sheet.setClickable(true);
        scroll.addView(sheet);
        LinearLayout head=line(36);
        TextView title=text(recent?"최근 앱":"앱 목록",19,0xfff7fbff);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        title.setPadding(dp(7),0,dp(9),0);
        head.addView(title);
        counter=text("",15,0xff80e4d0);
        counter.setGravity(Gravity.START|Gravity.CENTER_VERTICAL);
        head.addView(counter,new LinearLayout.LayoutParams(0,-1,1));
        head.addView(button("×","목록 닫기",v->finish()),dp(34),dp(34));
        sheet.setFocusableInTouchMode(true);
        sheet.requestFocus();
        search=new EditText(this);
        search.setHint("앱 이름 검색");
        search.setSingleLine(true);
        search.setTextSize(14);
        search.setHintTextColor(0xffa3b4c4);
        search.setBackgroundResource(R.drawable.entry);
        search.setPadding(dp(14),0,dp(10),0);
        LinearLayout.LayoutParams field=new LinearLayout.LayoutParams(-1,dp(40));
        field.setMargins(dp(5),dp(12),dp(5),dp(7));
        sheet.addView(search,field);
        grid=new GridLayout(this);
        grid.setColumnCount(2);
        sheet.addView(grid,-1,-2);
        empty=text("",15,0xffb5c7d6);
        sheet.addView(empty,-1,dp(116));
        LinearLayout nav=line(42);
        nav.addView(button("‹","이전 페이지",v->draw(-4)),dp(34),dp(34));
        page=text("",14,0xffcadbe7);
        nav.addView(page,new LinearLayout.LayoutParams(0,-1,1));
        nav.addView(button("›","다음 페이지",v->draw(4)),dp(34),dp(34));
        if(recent)setRecentsScreenshotEnabled(false);
        setContentView(shade);
        if(recent)Pipe.active=this;
        search.addTextChangedListener(this);
        search.setOnEditorActionListener((v,id,event)->{act(index,false);return true;});
        draw(0);
    }
    private final android.content.BroadcastReceiver closed=new android.content.BroadcastReceiver(){
        public void onReceive(android.content.Context context,android.content.Intent intent){
            int i=tasks.indexOf(intent.getStringExtra("task"));
            if(i>=0){labels[i]=null;draw(0);}
        }
    };
    @Override protected void onDestroy(){
        if(Pipe.active==this)Pipe.active=null;
        if(recent)unregisterReceiver(closed);
        super.onDestroy();
    }
    private void act(int pos,boolean close){
        if(pos<0||pos>=count)return;
        int i=rows[pos];
        LauncherActivityInfo a=apps.get(i);
        if(recent){
            android.util.Log.i("FW3Task",(close?"fw3-close ":"fw3-focus ")+tasks.get(i)+" "+a.getComponentName().getPackageName());
            if(close)grid.postDelayed(()->{
                if(!isFinishing()&&!isDestroyed()&&labels[i]!=null)
                    Toast.makeText(this,"작업 종료를 확인할 수 없습니다. FW3 App Player 연결을 확인하세요.",Toast.LENGTH_SHORT).show();
            },3500);
        }else if(!close){
            try {launcher.startMainActivity(a.getComponentName(),a.getUser(),null,null);finish();}
            catch(RuntimeException ex){Toast.makeText(this,"앱을 열 수 없습니다.",Toast.LENGTH_SHORT).show();}
        }
    }
    private void draw(int move){
        int result=select(labels,search.getText().toString().trim().toLowerCase(Locale.ROOT),rows,index,move);
        count=result<0?0:result>>>16;
        index=result<0?0:result&65535;
        counter.setText(Integer.toString(count));
        page.setText((1+index/4)+" / "+((count+3)/4));
        ((View)page.getParent()).setVisibility(count>4?View.VISIBLE:View.GONE);
        empty.setVisibility(count==0?View.VISIBLE:View.GONE);
        empty.setText(search.length()>0?"검색 결과가 없습니다":"표시할 앱이 없습니다");
        grid.removeAllViews();
        int visible=Math.min(4,count-index/4*4);
        boolean single=visible==1&&recent;
        tileHeight=single?Math.min(baseHeight*2,baseHeight+dp(260)):baseHeight;
        for(int slot=0;slot<(single?1:(visible+1)/2*2);slot++){
            final int pos=index/4*4+slot;
            FrameLayout tile=new FrameLayout(this);
            GridLayout.LayoutParams p=new GridLayout.LayoutParams(GridLayout.spec(slot/2),GridLayout.spec(slot%2,single?2:1,1f));
            p.width=0;p.height=tileHeight;
            p.setMargins(dp(5),dp(5),dp(5),dp(5));
            grid.addView(tile,p);
            if(pos>=count)continue;
            LauncherActivityInfo a=apps.get(rows[pos]);
            tile.setBackgroundResource(R.drawable.tilebg);
            tile.setClipToOutline(true);
            tile.setSelected(index==pos);
            tile.setOnClickListener(v->act(pos,false));
            tile.setPointerIcon(PointerIcon.getSystemIcon(this,PointerIcon.TYPE_HAND));
            ImageView icon=new ImageView(this);
            icon.setImageDrawable(a.getIcon(0));
            int size=Math.min(dp(104),tileHeight-dp(72));
            FrameLayout.LayoutParams ip=new FrameLayout.LayoutParams(size,size,Gravity.TOP|Gravity.CENTER_HORIZONTAL);
            ip.topMargin=(tileHeight-size-dp(40))/2;
            tile.addView(icon,ip);
            if(recent){
                String id=tasks.get(rows[pos]);
                icon.setTag(id);
                if(previews.containsKey(id))preview(icon,previews.get(id));
            }
            TextView label=text(a.getLabel().toString(),16,0xffeff7ff);
            label.setSingleLine(true);
            label.setEllipsize(TextUtils.TruncateAt.END);
            label.setPadding(dp(6),0,dp(6),dp(8));
            tile.addView(label,new FrameLayout.LayoutParams(-1,dp(44),Gravity.BOTTOM));
            tile.setTooltipText(a.getLabel());
            if(recent){
                FrameLayout.LayoutParams xp=new FrameLayout.LayoutParams(dp(36),dp(36),Gravity.TOP|Gravity.END);
                xp.setMargins(0,dp(7),dp(7),0);
                tile.addView(button("×",a.getLabel()+" 닫기",v->act(pos,true)),xp);
            }
        }
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e){
        if(e.getAction()==MotionEvent.ACTION_SCROLL&&count>4){
            draw(e.getAxisValue(MotionEvent.AXIS_VSCROLL)>0?-4:4);return true;
        }
        return super.dispatchGenericMotionEvent(e);
    }
    @Override public boolean dispatchKeyEvent(KeyEvent e){
        if(e.getAction()==KeyEvent.ACTION_DOWN){
            switch(e.getKeyCode()){
            case KeyEvent.KEYCODE_ESCAPE:finish();return true;
            case KeyEvent.KEYCODE_PAGE_UP:draw(-4);return true;
            case KeyEvent.KEYCODE_PAGE_DOWN:draw(4);return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:draw(2);return true;
            case KeyEvent.KEYCODE_DPAD_UP:draw(-2);return true;
            case KeyEvent.KEYCODE_DPAD_LEFT:if(search.hasFocus()&&search.length()>0)break;draw(-1);return true;
            case KeyEvent.KEYCODE_DPAD_RIGHT:if(search.hasFocus()&&search.length()>0)break;draw(1);return true;
            case KeyEvent.KEYCODE_FORWARD_DEL:if(search.hasFocus()&&search.length()>0)break;if(e.getRepeatCount()==0)act(index,true);return true;
            case KeyEvent.KEYCODE_ENTER:if(getCurrentFocus()==null||getCurrentFocus()==sheet||search.hasFocus()){act(index,false);return true;}break;
            default:if(e.isPrintingKey())search.requestFocus();
            }
        }
        return super.dispatchKeyEvent(e);
    }
    public void afterTextChanged(Editable e){index=0;draw(0);}
    public void beforeTextChanged(CharSequence s,int a,int b,int c){}
    public void onTextChanged(CharSequence s,int a,int b,int c){}
}
