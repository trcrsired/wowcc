local addon_name, ns = ...

local __hellocpp_module = (function()
local __w2l=(function()local W={}local __u32mod=4294967296 local __MAXU32=4294967295 local __i32sign=2147483648 local __bit_band=bit.band local __bit_bor=bit.bor local __bit_bxor=bit.bxor local __bit_lshift=bit.lshift local __bit_rshift=bit.rshift local function __trap(msg)error("wasm trap: "..msg,0)end local function __u32(x)if x<0 then if x>-__u32mod then return x+__u32mod end elseif x<__u32mod then return x end return x%__u32mod end W.u32=__u32 W.band=__bit_band W.bxor=__bit_bxor W.shl=__bit_lshift W.shr_u=__bit_rshift local function __mem_zero_range(mem,first,last)for cell=first,last-1 do mem[cell]=0 end end local function __mem_read8(mem,addr)if addr<0 or addr+1>mem.len then __trap("out of bounds memory access")end local b=addr%4 local v=mem[(addr-b)*0.25]return math.floor(v/(2^(b*8)))%256 end local function __mem_write8(mem,addr,val)if addr<0 or addr+1>mem.len then __trap("out of bounds memory access")end val=__u32(val)%256 local b=addr%4 local cell=(addr-b)*0.25 local old=mem[cell]local factor=2^(b*8)local oldb=math.floor(old/factor)%256 local nv=old-oldb*factor+val*factor mem[cell]=nv%__u32mod end local function __mem_read16(mem,addr)return __mem_read8(mem,addr)+__mem_read8(mem,addr+1)*256 end local function __mem_write16(mem,addr,val)val=__u32(val)__mem_write8(mem,addr,val%256)__mem_write8(mem,addr+1,math.floor(val/256)%256)end local function __mem_read32(mem,addr)if addr<0 or addr+4>mem.len then __trap("out of bounds memory access")end if addr%4==0 then return mem[addr*0.25]end return __mem_read8(mem,addr)+__mem_read8(mem,addr+1)*256+__mem_read8(mem,addr+2)*65536+__mem_read8(mem,addr+3)*16777216 end local function __mem_write32(mem,addr,val)val=__u32(val)if addr<0 or addr+4>mem.len then __trap("out of bounds memory access")end if addr%4==0 then mem[addr*0.25]=val return end __mem_write8(mem,addr,val%256)__mem_write8(mem,addr+1,math.floor(val/256)%256)__mem_write8(mem,addr+2,math.floor(val/65536)%256)__mem_write8(mem,addr+3,math.floor(val/16777216)%256)end local function __mem_grow(mem,delta)delta=__u32(delta)local old=math.floor(mem.len/65536)local mx=mem.max or 65536 if mx>65536 then mx=65536 end if mem.tagging and mx>4096 then mx=4096 end if delta>mx-old then return-1 end local old_len=mem.len local new_len=old_len+delta*65536 __mem_zero_range(mem,old*16384,(old+delta)*16384)mem.len=new_len return old end local function __mem_init(mem,offset,data)if offset<0 or offset+#data>mem.len then __trap("out of bounds memory access")end for i=1,#data do __mem_write8(mem,offset+i-1,string.byte(data,i))end end local function __new_memory(pages,max)local mem={len=pages*65536,max=max or 65536}__mem_zero_range(mem,0,pages*16384)mem.read8=function(addr)return __mem_read8(mem,addr)end mem.read16=function(addr)return __mem_read16(mem,addr)end mem.read32=function(addr)return __mem_read32(mem,addr)end mem.write8=function(addr,val)__mem_write8(mem,addr,val)end mem.write16=function(addr,val)__mem_write16(mem,addr,val)end mem.write32=function(addr,val)__mem_write32(mem,addr,val)end mem.grow=function(delta)return __mem_grow(mem,delta)end mem.read_bytes=function(addr,len)local out={}for i=1,len do out[i]=__mem_read8(mem,addr+i-1)end return out end mem.write_bytes=function(addr,bytes)for i=1,#bytes do __mem_write8(mem,addr+i-1,bytes[i])end end return mem end local function __new_table(initial,max)return{cells={},size=initial,max=max or initial}end W.mem_read32=__mem_read32 W.mem_init=__mem_init W.new_memory=__new_memory W.new_table=__new_table return W end)()local function __w2l_instantiate(__imports)__imports=__imports or{}local W=__w2l local W_new_memory,W_new_table,W_shr_u,W_bxor,W_shl,W_mem_read32,W_band,W_u32,W_mem_init=W.new_memory,W.new_table,W.shr_u,W.bxor,W.shl,W.mem_read32,W.band,W.u32,W.mem_init local F={}local __G={}local __T={}local __M=nil local E={}local __FT={}__FT[0]=0 __FT[1]=0 __FT[2]=1 __FT[3]=1 __FT[4]=2 __FT[5]=3 __FT[6]=3 __FT[7]=0 __FT[8]=0 __FT[9]=1 __FT[10]=1 __FT[11]=2 __M=W_new_memory(2,65536)__T[0]=W_new_table(1,1)F[0]=function(v0)local v1,v2,v3 local pc=0 while true do if pc==0 then v1=v0 v2=3 v3=(v1*3+7)%4294967296 if v3>=2147483648 then v3=v3-4294967296 end return v3 else error("invalid state",0)end end end F[1]=function(v0)local v1,v2,v3,v4,v5,v6,v7,v8,v9,v10,v11,v12,v13,v14,v15,v16,v17,v18,v19,v20,v21,v22,v23,v24,v25,v26,v27,v28,v29,v30,v31,v32,v33,v34,v35,v36,v37,v38,v39,v40,v41,v42,v43,v44,v45,v46,v47,v48,v49,v50,v51,v52,v53,v54,v55,v56,v57,v58,v59,v60,v61,v62,v63,v64,v65,v66,v67,v68,v69,v70,v71,v72,v73,v74,v75,v76,v77,v78,v79,v80,v81,v82,v83,v84,v85,v86,v87,v88,v89,v90,v91,v92,v93,v94,v95,v96,v97 local pc=0 while true do if pc==0 then v1=v0 v2=1664525 v3=(v1*1664525+1013904223)%4294967296 if v3>=2147483648 then v3=v3-4294967296 end v0=v3 v4=7 v5=W_shr_u(v3,v4)if v5<0 then v5=v5+4294967296 end if v5>=2147483648 then v5=v5-4294967296 end v6=v0 v7=W_bxor(v5,v6)if v7<0 then v7=v7+4294967296 end if v7>=2147483648 then v7=v7-4294967296 end v8=1664525 v9=(v7*1664525+1013904223)%4294967296 if v9>=2147483648 then v9=v9-4294967296 end v0=v9 v10=7 v11=W_shr_u(v9,v10)if v11<0 then v11=v11+4294967296 end if v11>=2147483648 then v11=v11-4294967296 end v12=v0 v13=W_bxor(v11,v12)if v13<0 then v13=v13+4294967296 end if v13>=2147483648 then v13=v13-4294967296 end v14=1664525 v15=(v13*1664525+1013904223)%4294967296 if v15>=2147483648 then v15=v15-4294967296 end v0=v15 v16=7 v17=W_shr_u(v15,v16)if v17<0 then v17=v17+4294967296 end if v17>=2147483648 then v17=v17-4294967296 end v18=v0 v19=W_bxor(v17,v18)if v19<0 then v19=v19+4294967296 end if v19>=2147483648 then v19=v19-4294967296 end v20=1664525 v21=(v19*1664525+1013904223)%4294967296 if v21>=2147483648 then v21=v21-4294967296 end v0=v21 v22=7 v23=W_shr_u(v21,v22)if v23<0 then v23=v23+4294967296 end if v23>=2147483648 then v23=v23-4294967296 end v24=v0 v25=W_bxor(v23,v24)if v25<0 then v25=v25+4294967296 end if v25>=2147483648 then v25=v25-4294967296 end v26=1664525 v27=(v25*1664525+1013904223)%4294967296 if v27>=2147483648 then v27=v27-4294967296 end v0=v27 v28=7 v29=W_shr_u(v27,v28)if v29<0 then v29=v29+4294967296 end if v29>=2147483648 then v29=v29-4294967296 end v30=v0 v31=W_bxor(v29,v30)if v31<0 then v31=v31+4294967296 end if v31>=2147483648 then v31=v31-4294967296 end v32=1664525 v33=(v31*1664525+1013904223)%4294967296 if v33>=2147483648 then v33=v33-4294967296 end v0=v33 v34=7 v35=W_shr_u(v33,v34)if v35<0 then v35=v35+4294967296 end if v35>=2147483648 then v35=v35-4294967296 end v36=v0 v37=W_bxor(v35,v36)if v37<0 then v37=v37+4294967296 end if v37>=2147483648 then v37=v37-4294967296 end v38=1664525 v39=(v37*1664525+1013904223)%4294967296 if v39>=2147483648 then v39=v39-4294967296 end v0=v39 v40=7 v41=W_shr_u(v39,v40)if v41<0 then v41=v41+4294967296 end if v41>=2147483648 then v41=v41-4294967296 end v42=v0 v43=W_bxor(v41,v42)if v43<0 then v43=v43+4294967296 end if v43>=2147483648 then v43=v43-4294967296 end v44=1664525 v45=(v43*1664525+1013904223)%4294967296 if v45>=2147483648 then v45=v45-4294967296 end v0=v45 v46=7 v47=W_shr_u(v45,v46)if v47<0 then v47=v47+4294967296 end if v47>=2147483648 then v47=v47-4294967296 end v48=v0 v49=W_bxor(v47,v48)if v49<0 then v49=v49+4294967296 end if v49>=2147483648 then v49=v49-4294967296 end v50=1664525 v51=(v49*1664525+1013904223)%4294967296 if v51>=2147483648 then v51=v51-4294967296 end v0=v51 v52=7 v53=W_shr_u(v51,v52)if v53<0 then v53=v53+4294967296 end if v53>=2147483648 then v53=v53-4294967296 end v54=v0 v55=W_bxor(v53,v54)if v55<0 then v55=v55+4294967296 end if v55>=2147483648 then v55=v55-4294967296 end v56=1664525 v57=(v55*1664525+1013904223)%4294967296 if v57>=2147483648 then v57=v57-4294967296 end v0=v57 v58=7 v59=W_shr_u(v57,v58)if v59<0 then v59=v59+4294967296 end if v59>=2147483648 then v59=v59-4294967296 end v60=v0 v61=W_bxor(v59,v60)if v61<0 then v61=v61+4294967296 end if v61>=2147483648 then v61=v61-4294967296 end v62=1664525 v63=(v61*1664525+1013904223)%4294967296 if v63>=2147483648 then v63=v63-4294967296 end v0=v63 v64=7 v65=W_shr_u(v63,v64)if v65<0 then v65=v65+4294967296 end if v65>=2147483648 then v65=v65-4294967296 end v66=v0 v67=W_bxor(v65,v66)if v67<0 then v67=v67+4294967296 end if v67>=2147483648 then v67=v67-4294967296 end v68=1664525 v69=(v67*1664525+1013904223)%4294967296 if v69>=2147483648 then v69=v69-4294967296 end v0=v69 v70=7 v71=W_shr_u(v69,v70)if v71<0 then v71=v71+4294967296 end if v71>=2147483648 then v71=v71-4294967296 end v72=v0 v73=W_bxor(v71,v72)if v73<0 then v73=v73+4294967296 end if v73>=2147483648 then v73=v73-4294967296 end v74=1664525 v75=(v73*1664525+1013904223)%4294967296 if v75>=2147483648 then v75=v75-4294967296 end v0=v75 v76=7 v77=W_shr_u(v75,v76)if v77<0 then v77=v77+4294967296 end if v77>=2147483648 then v77=v77-4294967296 end v78=v0 v79=W_bxor(v77,v78)if v79<0 then v79=v79+4294967296 end if v79>=2147483648 then v79=v79-4294967296 end v80=1664525 v81=(v79*1664525+1013904223)%4294967296 if v81>=2147483648 then v81=v81-4294967296 end v0=v81 v82=7 v83=W_shr_u(v81,v82)if v83<0 then v83=v83+4294967296 end if v83>=2147483648 then v83=v83-4294967296 end v84=v0 v85=W_bxor(v83,v84)if v85<0 then v85=v85+4294967296 end if v85>=2147483648 then v85=v85-4294967296 end v86=1664525 v87=(v85*1664525+1013904223)%4294967296 if v87>=2147483648 then v87=v87-4294967296 end v0=v87 v88=7 v89=W_shr_u(v87,v88)if v89<0 then v89=v89+4294967296 end if v89>=2147483648 then v89=v89-4294967296 end v90=v0 v91=W_bxor(v89,v90)if v91<0 then v91=v91+4294967296 end if v91>=2147483648 then v91=v91-4294967296 end v92=1664525 v93=(v91*1664525+1013904223)%4294967296 if v93>=2147483648 then v93=v93-4294967296 end v0=v93 v94=7 v95=W_shr_u(v93,v94)if v95<0 then v95=v95+4294967296 end if v95>=2147483648 then v95=v95-4294967296 end v96=v0 v97=W_bxor(v95,v96)if v97<0 then v97=v97+4294967296 end if v97>=2147483648 then v97=v97-4294967296 end return v97 else error("invalid state",0)end end end F[2]=function()local v0 local pc=0 while true do if pc==0 then v0=65536 return v0 else error("invalid state",0)end end end F[3]=function()local v0 local pc=0 while true do if pc==0 then v0=44 return v0 else error("invalid state",0)end end end F[4]=function(v0,v1)local v2,v3,v4,v5,v6,v7,v8,v9,v10,v11,v12,v13,v14,v15,v16,v17,v18,v19,v20,v21,v22,v23,v24,v25,v26,v27,v28,v29,v30,v31,v32,v33,v34,v35,v36,v37,v38,v39,v40,v41,v42,v43,v44,v45,v46,v47,v48,v49,v50,v51,v52,v53,v54,v55,v56,v57,v58,v59,v60,v61,v62,v63,v64,v65,v66,v67,v68,v69,v70,v71,v72,v73 local pc=0 while true do if pc==3 then v73=v4 return v73 elseif pc==4 then v57=v0 v58=v3 v59=2 v60=W_shl(v58,v59)if v60<0 then v60=v60+4294967296 end if v60>=2147483648 then v60=v60-4294967296 end v61=v57+v60 if v61>2147483647 then v61=v61-4294967296 elseif v61<-2147483648 then v61=v61+4294967296 end v1=v61 pc=11 elseif pc==6 then v55=v2 v56=(v55==0)and 1 or 0 if v56~=0 then pc=3 else pc=9 end elseif pc==7 then v24=v1 v25=12 v26=v24+v25 if v26>2147483647 then v26=v26-4294967296 elseif v26<-2147483648 then v26=v26+4294967296 end v27=v26 if v27<0 then v27=v27+4294967296 end if v27+4<=__M.len and v27%4==0 then v28=__M[v27*0.25]else v28=W_mem_read32(__M,v27)end if v28>=2147483648 then v28=v28-4294967296 end v29=v1 v30=8 v31=v29+v30 if v31>2147483647 then v31=v31-4294967296 elseif v31<-2147483648 then v31=v31+4294967296 end v32=v31 if v32<0 then v32=v32+4294967296 end if v32+4<=__M.len and v32%4==0 then v33=__M[v32*0.25]else v33=W_mem_read32(__M,v32)end if v33>=2147483648 then v33=v33-4294967296 end v34=v1 v35=4 v36=v34+v35 if v36>2147483647 then v36=v36-4294967296 elseif v36<-2147483648 then v36=v36+4294967296 end v37=v36 if v37<0 then v37=v37+4294967296 end if v37+4<=__M.len and v37%4==0 then v38=__M[v37*0.25]else v38=W_mem_read32(__M,v37)end if v38>=2147483648 then v38=v38-4294967296 end v39=v1 v40=v39 if v40<0 then v40=v40+4294967296 end if v40+4<=__M.len and v40%4==0 then v41=__M[v40*0.25]else v41=W_mem_read32(__M,v40)end if v41>=2147483648 then v41=v41-4294967296 end v42=v4 v43=v41+v42 if v43>2147483647 then v43=v43-4294967296 elseif v43<-2147483648 then v43=v43+4294967296 end v44=v38+v43 if v44>2147483647 then v44=v44-4294967296 elseif v44<-2147483648 then v44=v44+4294967296 end v45=v33+v44 if v45>2147483647 then v45=v45-4294967296 elseif v45<-2147483648 then v45=v45+4294967296 end v46=v28+v45 if v46>2147483647 then v46=v46-4294967296 elseif v46<-2147483648 then v46=v46+4294967296 end v4=v46 v47=v1 v48=16 v49=v47+v48 if v49>2147483647 then v49=v49-4294967296 elseif v49<-2147483648 then v49=v49+4294967296 end v1=v49 v50=v5 v51=v3 v52=4 v53=v51+v52 if v53>2147483647 then v53=v53-4294967296 elseif v53<-2147483648 then v53=v53+4294967296 end v3=v53 v54=(v50~=v53)and 1 or 0 if v54~=0 then pc=7 else pc=8 end elseif pc==10 then pc=3 elseif pc==11 then v62=v1 v63=v62 if v63<0 then v63=v63+4294967296 end if v63+4<=__M.len and v63%4==0 then v64=__M[v63*0.25]else v64=W_mem_read32(__M,v63)end if v64>=2147483648 then v64=v64-4294967296 end v65=v4 v66=v64+v65 if v66>2147483647 then v66=v66-4294967296 elseif v66<-2147483648 then v66=v66+4294967296 end v4=v66 v67=v1 v68=4 v69=v67+v68 if v69>2147483647 then v69=v69-4294967296 elseif v69<-2147483648 then v69=v69+4294967296 end v1=v69 v70=v2 v71=-1 v72=v70+v71 if v72>2147483647 then v72=v72-4294967296 elseif v72<-2147483648 then v72=v72+4294967296 end v2=v72 if v72~=0 then pc=11 else pc=12 end elseif pc==0 then v2=0 v3=0 v4=0 v5=0 v6=v1 v7=1 v8=(v6>=v7)and 1 or 0 if v8~=0 then pc=1 else pc=2 end elseif pc==1 then v10=v1 v11=3 v12=W_band(v10,v11)if v12<0 then v12=v12+4294967296 end if v12>=2147483648 then v12=v12-4294967296 end v2=v12 v13=0 v3=v13 v14=0 v4=v14 v15=v1 v16=4 v17=(W_u32(v15)<W_u32(v16))and 1 or 0 if v17~=0 then pc=4 else pc=5 end elseif pc==2 then v9=0 return v9 elseif pc==5 then v18=v1 v19=2147483644 v20=W_band(v18,v19)if v20<0 then v20=v20+4294967296 end if v20>=2147483648 then v20=v20-4294967296 end v5=v20 v21=0 v3=v21 v22=v0 v1=v22 v23=0 v4=v23 pc=7 elseif pc==8 then pc=6 elseif pc==9 then pc=4 elseif pc==12 then pc=10 else error("invalid state",0)end end end F[5]=function()local pc=0 while true do if pc==0 then return else error("invalid state",0)end end end F[6]=function()local pc=0 while true do if pc==0 then F[5]()F[5]()return else error("invalid state",0)end end end F[7]=function(v0)local v1,v2 local pc=0 while true do if pc==0 then v1=v0 v2=F[0](v1)F[6]()return v2 else error("invalid state",0)end end end F[8]=function(v0)local v1,v2 local pc=0 while true do if pc==0 then v1=v0 v2=F[1](v1)F[6]()return v2 else error("invalid state",0)end end end F[9]=function()local v0 local pc=0 while true do if pc==0 then v0=F[2]()F[6]()return v0 else error("invalid state",0)end end end F[10]=function()local v0 local pc=0 while true do if pc==0 then v0=F[3]()F[6]()return v0 else error("invalid state",0)end end end F[11]=function(v0,v1)local v2,v3,v4 local pc=0 while true do if pc==0 then v2=v0 v3=v1 v4=F[4](v2,v3)F[6]()return v4 else error("invalid state",0)end end end do local __off=W_u32(65536)W_mem_init(__M,__off+0,"\072\101\108\108\111\032\102\114\111\109\032\067\043\043\032\118\105\097\032\119\097\115\109\032\045\062\032\119\111\119\099\099\032\045\062\032\087\111\087\032\076\117\097\033\000")end E["\109\101\109\111\114\121"]=__M E["\104\101\108\108\111"]=F[7]E["\099\104\101\099\107\115\117\109"]=F[8]E["\109\101\115\115\097\103\101\095\112\116\114"]=F[9]E["\109\101\115\115\097\103\101\095\108\101\110"]=F[10]E["\115\117\109\095\105\051\050"]=F[11]return{exports=E}end return{instantiate=__w2l_instantiate,new_memory=__w2l.new_memory,new_table=__w2l.new_table}
end)()

local function bytes_to_string(mem, addr, len)
	local bytes = mem.read_bytes(addr, len)
	local chars = {}
	for i = 1, len do
		chars[i] = string.char(bytes[i])
	end
	return table.concat(chars)
end

local function run_self_test()
	local results = {}
	local ok, err = pcall(function()
		local module = __hellocpp_module
		local instance = module.instantiate({})
		local e = instance.exports
		local mem = e.memory

		local hello = e.hello(5)
		assert(hello == 22, "hello(5) returned " .. tostring(hello))
		results[#results + 1] = "hello(5) = " .. tostring(hello)

		local csum = e.checksum(12345)
		results[#results + 1] = "checksum(12345) = " .. tostring(csum)

		local msg = bytes_to_string(mem, e.message_ptr(), e.message_len())
		assert(msg == "Hello from C++ via wasm -> wowcc -> WoW Lua!", "message mismatch: " .. msg)
		results[#results + 1] = "message = " .. msg

		local old_pages = mem.grow(1)
		assert(old_pages == 2, "grow returned " .. tostring(old_pages))
		local base = old_pages * 65536
		mem.write32(base, 10)
		mem.write32(base + 4, 20)
		mem.write32(base + 8, 30)
		mem.write32(base + 12, 40)
		local sum = e.sum_i32(base, 4)
		assert(sum == 100, "sum_i32 returned " .. tostring(sum))
		results[#results + 1] = "linear memory sum_i32 = " .. tostring(sum)
		results[#results + 1] = "C++ -> wasm -> Lua pipeline OK"
	end)

	if not ok then
		results[#results + 1] = "ERROR: " .. tostring(err)
	end

	local text = table.concat(results, "\n")
	if DEFAULT_CHAT_FRAME then
		for _, line in ipairs(results) do
			DEFAULT_CHAT_FRAME:AddMessage("|cff00ff00[HelloCpp]|r " .. line)
		end
	end
	print("[HelloCpp] " .. table.concat(results, " | "))
	return ok, text
end

local function make_movable(frame)
	frame:SetMovable(true)
	frame:EnableMouse(true)
	frame:RegisterForDrag("LeftButton")
	frame:SetClampedToScreen(true)
	frame:SetScript("OnDragStart", function(self)
		self:StartMoving()
	end)
	frame:SetScript("OnDragStop", function(self)
		self:StopMovingOrSizing()
	end)
end

local function show_frame(text)
	if not CreateFrame then
		return
	end
	local frame = HelloCppFrame
	if frame then
		frame.text:SetText(text)
		frame:Show()
		return
	end
	frame = CreateFrame("Frame", "HelloCppFrame", UIParent, "BasicFrameTemplateWithInset")
	frame:SetSize(640, 220)
	frame:SetPoint("CENTER")
	make_movable(frame)
	if frame.TitleText then
		frame.TitleText:SetText("HelloCpp (C++ -> wasm -> Lua) — drag to move")
	end
	local fs = frame:CreateFontString(nil, "OVERLAY", "GameFontHighlight")
	fs:SetPoint("TOPLEFT", 16, -36)
	fs:SetPoint("BOTTOMRIGHT", -16, 46)
	fs:SetJustifyH("LEFT")
	fs:SetText(text)
	local button = CreateFrame("Button", nil, frame, "UIPanelButtonTemplate")
	button:SetSize(120, 24)
	button:SetPoint("BOTTOMRIGHT", -16, 14)
	button:SetText("Relaunch")
	button:SetScript("OnClick", function()
		local _, new_text = run_self_test()
		show_frame(new_text)
	end)
	frame.text = fs
	frame.button = button
	frame:Show()
end

SLASH_HELLOCPP1 = "/hellocpp"
SlashCmdList["HELLOCPP"] = function()
	local _, text = run_self_test()
	show_frame(text)
end
